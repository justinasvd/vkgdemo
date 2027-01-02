// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <cassert>

export module gdemo:render_graph;

import :barrier_plan;
import :frame_context;
import :frame_plan;
import :swapchain;
import :shader;
import :gpu_image;
import :pipeline;
import :stage_time;

namespace gdemo
{

export class render_graph;

/// @brief Anything in the graph that has a name.
class named_resource
{
private:
    std::string name_;

public:
    explicit named_resource(std::string_view name)
        : name_(name)
    {
    }

    // The graph hands out references
    named_resource(const named_resource&) = delete;
    named_resource& operator=(const named_resource&) = delete;

    [[nodiscard]] const std::string& name() const { return name_; }
};

/// @brief What stages read and write.
class render_resource : public named_resource
{
public:
    using named_resource::named_resource;

    /// @brief Counts the resources of the same kind that the graph got before this one.
    [[nodiscard]] std::uint32_t index() const noexcept { return index_; }

private:
    friend class render_graph;

    std::uint32_t index_ = 0;
};

/// @brief The nodes of one type. They never move, because everyone refers to them.
template <typename T> using node_list = std::deque<T>;

/// @brief The Vulkan side of a buffer_resource.
/// @details The first upload creates the buffer, because its size isn't known before that.
struct physical_buffer {
    std::optional<gpu_memory_buffer> buffer;
    vk::DeviceSize capacity = 0;
    access_state state;
    bool needs_zeros = false;
};

/// @brief The Vulkan side of an image_resource: an image owned by the graph, or a stand-in for the
/// swapchain image that the current frame has acquired.
class physical_image
{
public:
    /// @param level_views One for each mip level. Only for storage images.
    /// @param sampler Null if the image isn't sampled
    physical_image(gpu_image img, std::vector<vk::raii::ImageView> level_views, vk::Extent2D extent,
                   vk::raii::Sampler sampler)
        : extent_(extent)
        , owned_(std::move(img))
        , level_views_(std::move(level_views))
        , sampler_(std::move(sampler))
    {
        targets_.emplace_back(owned_->image(), owned_->view());
    }

    explicit physical_image(const swapchain& swapch)
        : extent_(swapch.extent())
    {
        targets_.reserve(swapch.image_count());
        for (std::uint32_t i = 0; i != swapch.image_count(); ++i) {
            targets_.emplace_back(swapch.image(i), swapch.view(i));
        }
    }

    [[nodiscard]] bool is_swapchain() const noexcept { return !owned_; }

    [[nodiscard]] vk::Image image(std::uint32_t image_index) const
    {
        return targets_[owned_ ? 0 : image_index].first;
    }
    [[nodiscard]] vk::ImageView view(std::uint32_t image_index) const
    {
        return targets_[owned_ ? 0 : image_index].second;
    }
    [[nodiscard]] std::span<const vk::raii::ImageView> level_views() const noexcept
    {
        return level_views_;
    }
    [[nodiscard]] vk::Sampler sampler() const noexcept { return *sampler_; }
    [[nodiscard]] vk::Extent2D extent() const noexcept { return extent_; }

    // Frames in flight share the images owned by the graph, so the state carries over, and the
    // first barrier of a frame also orders it after the previous frame.
    access_state state;

    // Other images in the same memory
    std::vector<resource_ref> neighbors;

private:
    vk::Extent2D extent_;
    std::optional<gpu_image> owned_;
    std::vector<vk::raii::ImageView> level_views_;
    vk::raii::Sampler sampler_{nullptr};
    std::vector<std::pair<vk::Image, vk::ImageView>> targets_;
};

/// @brief The Vulkan side of a texture_resource.
struct physical_texture {
    gpu_image image;
    vk::raii::Sampler sampler;
    access_state state;
};

/// @brief What the descriptors of a stage refer to.
struct descriptor_contents {
    // They point into the two below, and don't have a set yet
    std::vector<vk::WriteDescriptorSet> writes;
    std::vector<vk::DescriptorBufferInfo> buffers;
    std::vector<vk::DescriptorImageInfo> images;
};

/// @brief The descriptors of a stage. All of them are null if it binds nothing.
struct stage_descriptors {
    vk::raii::DescriptorPool pool{nullptr};
    vk::raii::DescriptorSetLayout layout{nullptr};
    vk::DescriptorSet set;
};

/// @brief The Vulkan side of a compute_stage.
export struct compute_pass {
    stage_descriptors descriptors;
    vk::raii::PipelineLayout layout;
    vk::raii::Pipeline pipe;
};

/// @brief The Vulkan side of a graphics_stage.
export struct graphics_pass {
    stage_descriptors descriptors;
    vk::raii::PipelineLayout layout;
    attachment_formats formats;
    vk::raii::Pipeline pipe{nullptr}; // Stays null if the stage has no shaders
    vk::Extent2D extent;
};

export class buffer_resource : public render_resource
{
public:
    using runtime_type = physical_buffer;
    static constexpr resource_kind kind = resource_kind::buffer;

    buffer_resource(std::string_view name, vk::BufferUsageFlags usage)
        : render_resource(name)
        , usage_(usage)
    {
    }

    vk::BufferUsageFlags usage() const noexcept { return usage_; }

    std::span<const std::byte> data() const noexcept { return pending_upload_data_; }

    bool has_pending_upload() const noexcept { return !pending_upload_data_.empty(); }

    /// @brief Size of a single vertex or index, known once data has been scheduled.
    std::uint32_t element_size() const noexcept { return element_size_; }

    std::span<const vk::VertexInputAttributeDescription> vertex_attributes() const noexcept
    {
        return vertex_attributes_;
    }

    /// @brief Describes one member of a vertex. Only for vertex buffers.
    /// @param offset From the start of the vertex
    void add_vertex_attribute(vk::Format format, std::uint32_t offset)
    {
        if (!(usage_ & vk::BufferUsageFlagBits::eVertexBuffer)) {
            throw std::logic_error{"add_vertex_attribute is only valid for vertex buffers"};
        }
        vertex_attributes_.emplace_back(static_cast<std::uint32_t>(vertex_attributes_.size()), 0u,
                                        format, offset);
    }

    /// @brief Makes room for `count` elements that stages write. They start out as zeros.
    template <typename T> void reserve(std::size_t count) noexcept
    {
        static_assert(sizeof(T) % 4 == 0); // What vkCmdFillBuffer asks for
        reserved_size_ = count * sizeof(T);
        element_size_ = sizeof(T);
    }

    /// @brief Uploads `data` when the next frame is recorded. Until then it must stay valid.
    void schedule_upload(std::span<const std::byte> data) noexcept
    {
        pending_upload_data_ = data;
        element_size_ = 1;
    }
    template <typename T> void schedule_upload(std::span<const T> data) noexcept
    {
        pending_upload_data_ = std::as_bytes(data);
        element_size_ = sizeof(T);
    }

    /// @brief Uploads `data` whenever a frame is recorded, for what stages change but have to find
    /// as new. It must stay valid.
    template <typename T> void upload_every_frame(std::span<const T> data) noexcept
    {
        schedule_upload(data);
        repeats_upload_ = true;
    }

private:
    friend class render_graph;

    std::vector<vk::VertexInputAttributeDescription> vertex_attributes_;

    std::span<const std::byte> pending_upload_data_;
    std::size_t reserved_size_ = 0;
    std::uint32_t element_size_ = 0;

    vk::BufferUsageFlags usage_;
    bool repeats_upload_ = false;
};

export class image_resource : public render_resource
{
public:
    using runtime_type = physical_image;
    static constexpr resource_kind kind = resource_kind::image;

    image_resource(std::string_view name, vk::ImageUsageFlags usage)
        : render_resource(name)
        , usage_(usage)
    {
    }

    vk::ImageUsageFlags usage() const noexcept { return usage_; }

    /// @brief Sets the format. Depth stencil attachments need one of the vk::Format::eD*.
    /// @details Has no effect with bind_to_swapchain().
    void format(vk::Format format) noexcept { format_ = format; }
    vk::Format format() const noexcept { return format_; }

    /// @brief Makes this image smaller than the swapchain, by halving its size `n` times.
    /// @details Has no effect with bind_to_swapchain().
    void halve(std::uint32_t n) noexcept { halvings_ = n; }

    /// @brief Gives this image all the mip levels that it can have. Only compute stages can write
    /// such an image.
    void add_mip_levels() noexcept { has_mip_levels_ = true; }
    [[nodiscard]] bool has_mip_levels() const noexcept { return has_mip_levels_; }

    /// @brief Gives this image a size of its own, and makes it keep what stages draw from one frame
    /// to the next, whatever happens to the swapchain.
    /// @details So load_op::load works for the first stage that writes it, too. What it finds in
    /// the very first frame is nothing in particular. Has no effect with bind_to_swapchain().
    void persist(vk::Extent2D extent) noexcept { own_extent_ = extent; }
    [[nodiscard]] bool is_persistent() const noexcept { return own_extent_.has_value(); }

    /// @brief Makes shaders see a sampler2DShadow, which compares a value with the depth in the
    /// image. Only for depth attachments.
    /// @param op Applies to the value, the depth and a result of 1, in this order
    void compare(vk::CompareOp op) noexcept { compare_op_ = op; }
    [[nodiscard]] std::optional<vk::CompareOp> compare() const noexcept { return compare_op_; }

    /// @param full The size of the swapchain
    [[nodiscard]] vk::Extent2D extent(vk::Extent2D full) const noexcept
    {
        if (own_extent_) {
            return *own_extent_;
        }
        return mip_extent(full, halvings_);
    }

    [[nodiscard]] image_shape shape(vk::Extent2D extent) const noexcept
    {
        return {.mip_levels = has_mip_levels_ ? mip_level_count(extent) : 1};
    }

    /// @brief Makes this image stand for the swapchain image of the frame, whose format it takes.
    /// Only for color attachments, and for one image of a graph.
    void bind_to_swapchain() noexcept
    {
        assert(usage_ & vk::ImageUsageFlagBits::eColorAttachment);
        bound_to_swapchain_ = true;
    }
    bool is_bound_to_swapchain() const noexcept { return bound_to_swapchain_; }

private:
    vk::Format format_ = vk::Format::eUndefined;
    vk::ImageUsageFlags usage_;
    std::uint32_t halvings_ = 0;
    std::optional<vk::Extent2D> own_extent_;
    std::optional<vk::CompareOp> compare_op_;
    bool bound_to_swapchain_ = false;
    bool has_mip_levels_ = false;
};

/// @brief An image that is filled by the CPU and sampled by stages.
/// @details Shaders always see a sampler2DArray, whatever the number of layers.
export class texture_resource : public render_resource
{
public:
    using runtime_type = physical_texture;
    static constexpr resource_kind kind = resource_kind::texture;

    texture_resource(std::string_view name, vk::Format format, vk::Extent2D extent,
                     std::uint32_t mip_levels = 1, std::uint32_t layers = 1)
        : render_resource(name)
        , format_(format)
        , extent_(extent)
        , mip_levels_(mip_levels)
        , layers_(layers)
    {
    }

    vk::Format format() const noexcept { return format_; }
    vk::Extent2D extent() const noexcept { return extent_; }
    std::uint32_t mip_levels() const noexcept { return mip_levels_; }
    std::uint32_t layers() const noexcept { return layers_; }

    /// @brief What to sample outside of the texture. Repeats it by default.
    void address_mode(vk::SamplerAddressMode mode) noexcept { address_mode_ = mode; }
    vk::SamplerAddressMode address_mode() const noexcept { return address_mode_; }

    /// @brief Uploads the contents when the next frame is recorded.
    /// @param texels For every layer all of its mip levels, tightly packed
    void schedule_upload(std::vector<std::byte> texels)
    {
        if (texels.empty() || texels.size() % texel_count() != 0) {
            throw std::logic_error{
                std::format("The size of the data for texture '{}' is wrong", name())};
        }
        pending_upload_data_ = std::move(texels);
    }

private:
    friend class render_graph;

    /// @brief Counts all the mip levels of all the layers.
    [[nodiscard]] std::size_t texel_count() const noexcept
    {
        std::size_t n = 0;
        for (std::uint32_t mip = 0; mip != mip_levels_; ++mip) {
            const auto [width, height] = mip_extent(extent_, mip);
            n += std::size_t{width} * height;
        }
        return n * layers_;
    }

    vk::Format format_;
    vk::Extent2D extent_;
    std::uint32_t mip_levels_;
    std::uint32_t layers_;
    vk::SamplerAddressMode address_mode_ = vk::SamplerAddressMode::eRepeat;
    std::vector<std::byte> pending_upload_data_;
};

/// @brief What a resource holds between two writes.
/// @details A write takes one version and returns the next. Who reads or writes which version is
/// what orders the stages, not the order in which they are declared.
template <typename T> class resource_version
{
public:
    /// @brief What the resource holds before any stage has written it. In a buffer, that is what
    /// was uploaded, or else what the previous frame has left there.
    resource_version(const T& res) noexcept // NOLINT(google-explicit-constructor)
        : index_(res.index())
    {
    }

    [[nodiscard]] std::uint32_t index() const noexcept { return index_; }
    [[nodiscard]] std::uint32_t number() const noexcept { return number_; }

    [[nodiscard]] resource_version next() const noexcept
    {
        resource_version res{*this};
        ++res.number_;
        return res;
    }

private:
    std::uint32_t index_;
    std::uint32_t number_ = 0;
};

export using image_version = resource_version<image_resource>;
export using buffer_version = resource_version<buffer_resource>;

/// @brief A node that does work, as opposed to the resources it reads and writes.
class render_stage : public named_resource
{
protected:
    friend class render_graph;

    stage_io io_;
    std::vector<std::function<bool()>> read_conditions_; // One for each read; may be empty

    std::unordered_map<std::size_t, std::uint32_t> buffer_bindings_;
    std::vector<std::pair<std::vector<std::size_t>, std::uint32_t>> texture_bindings_;
    std::vector<std::pair<std::size_t, std::uint32_t>> image_bindings_;
    std::vector<std::pair<std::size_t, std::uint32_t>> storage_image_bindings_;

    std::vector<vk::PushConstantRange> push_constant_ranges_;

    std::function<bool()> condition_;

    std::string timed_as_;

    vk::ShaderStageFlags shader_stages_; // That can see the resources

    render_stage(std::string_view name, vk::ShaderStageFlags shader_stages)
        : named_resource(name)
        , shader_stages_(shader_stages)
    {
    }

    template <typename T>
    resource_version<T> add_write(const resource_version<T>& target, load_op load)
    {
        io_.writes.emplace_back(resource_ref{T::kind, target.index(), target.number()}, load);
        return target.next();
    }

    [[nodiscard]] vk::raii::PipelineLayout build_pipeline_layout(
        const device& dev, const stage_descriptors& descriptors) const;
    [[nodiscard]] descriptor_contents collect_descriptors(
        const node_list<buffer_resource>& buffers,
        std::span<const physical_buffer> physical_buffers,
        std::span<const physical_texture> physical_textures,
        const node_list<image_resource>& images,
        std::span<const physical_image> physical_images) const;
    [[nodiscard]] stage_descriptors build_descriptors(const device& dev,
                                                      const descriptor_contents& contents) const;
    /// @param contents As for build_descriptors, apart from what the writes refer to
    static void write_descriptors(const device& dev, const stage_descriptors& descriptors,
                                  descriptor_contents contents);

public:
    /// @brief Declares that this stage reads `res`, before it is written again.
    /// @param when Tells whether the current frame makes use of it. If empty, every frame does.
    /// Stages whose results aren't used are left out.
    template <typename T>
    void read(const resource_version<T>& res, std::function<bool()> when = {})
        requires std::derived_from<T, render_resource>
    {
        io_.reads.emplace_back(T::kind, res.index(), res.number());
        read_conditions_.push_back(std::move(when));
    }

    /// @overload
    template <typename T>
    void read(const T& res)
        requires std::derived_from<T, render_resource>
    {
        read(resource_version<T>{res});
    }

    /// @brief Makes `buffer` available to the shaders as `binding`.
    /// @details For uniform and storage buffers, `binding` is in descriptor set 0. The stage also
    /// has to declare that it reads or writes the buffer.
    void bind_buffer(const buffer_resource& buffer, std::uint32_t binding)
    {
        buffer_bindings_.emplace(buffer.index(), binding);
    }

    /// @brief Samples `tex` through `binding` in descriptor set 0. Implies read().
    void bind_texture(const texture_resource& tex, std::uint32_t binding)
    {
        bind_textures(std::array{std::cref(tex)}, binding);
    }

    /// @brief Makes an array of textures available as `binding` in descriptor set 0, for draw calls
    /// that use many of them. Implies read().
    void bind_textures(std::span<const std::reference_wrapper<const texture_resource>> textures,
                       std::uint32_t binding)
    {
        std::vector<std::size_t> indices;
        for (const texture_resource& tex : textures) {
            read(tex);
            indices.push_back(tex.index());
        }
        texture_bindings_.emplace_back(std::move(indices), binding);
    }

    /// @brief Samples what other stages have drawn, through `binding` in descriptor set 0. Implies
    /// read().
    /// @details Shaders see a sampler2D, which doesn't repeat, or what image_resource::compare()
    /// says. The image has to be created with vk::ImageUsageFlagBits::eSampled.
    /// @param when Tells whether the shaders use it in the current frame. See read().
    void bind_texture(const image_version& img, std::uint32_t binding,
                      std::function<bool()> when = {})
    {
        read(img, std::move(when));
        image_bindings_.emplace_back(img.index(), binding);
    }

    /// @brief Makes `img` available to the shaders as `binding` in descriptor set 0: as an array of
    /// max_mip_levels storage images, one for each mip level. The last level fills up the rest.
    /// @details The stage also has to declare that it writes the image, which has to be created
    /// with vk::ImageUsageFlagBits::eStorage.
    void bind_storage_image(const image_resource& img, std::uint32_t binding)
    {
        storage_image_bindings_.emplace_back(img.index(), binding);
    }

    /// @brief Enough for images of 32768 x 32768. Mirrored by shaders.
    static constexpr std::uint32_t max_mip_levels = 16;

    /// @brief Makes `range` available to the shaders. Each call needs stage flags of its own.
    void add_push_constant_range(const vk::PushConstantRange& range)
    {
        push_constant_ranges_.push_back(range);
    }

    /// @brief Leaves this stage out of the frames for which `fn` returns false.
    /// @details What it would have written keeps what it holds, which is nothing in particular for
    /// an image that no stage has written yet. Its place in the order stays the same. Stages whose
    /// results nobody needs then are left out as well, and don't need a condition of their own.
    void set_condition(std::function<bool()> fn) { condition_ = std::move(fn); }

    /// @brief Replaces the name in render_graph::stage_times(), for stages that are parts of one
    /// effect.
    void time_as(std::string name) { timed_as_ = std::move(name); }
};

/// @brief Runs a compute shader, which fills buffers and images.
export class compute_stage : public render_stage
{
public:
    using runtime_type = compute_pass;

    explicit compute_stage(std::string_view name)
        : render_stage(name, vk::ShaderStageFlagBits::eCompute)
    {
    }

    /// @brief Declares that this stage changes a storage buffer, after all that use `target`. It
    /// may read it as well.
    /// @return The version for the stages that come after this one. Each version can be written
    /// once, because the next one takes its place in memory.
    buffer_version write(const buffer_version& target) { return add_write(target, load_op::load); }

    /// @overload
    /// @param load Anything but load_op::clear
    image_version write(const image_version& target, load_op load)
    {
        assert(load != load_op::clear);
        return add_write(target, load);
    }

    /// @note `sh` must stay where it is for as long as the graph may be rebuilt.
    void set_shader(const shader& sh) noexcept
    {
        assert(sh.type() == vk::ShaderStageFlagBits::eCompute);
        shader_ = &sh;
    }

    /// @brief Sets a function that records the dispatches of this stage.
    /// @details It is called with the pipeline bound. Dispatches that depend on each other need
    /// barriers of their own.
    void set_on_record(std::function<void(const compute_pass&, const vk::raii::CommandBuffer&)> fn)
    {
        on_record_ = std::move(fn);
    }

private:
    friend class render_graph;

    const shader* shader_ = nullptr;
    std::function<void(const compute_pass&, const vk::raii::CommandBuffer&)> on_record_;
};

export class graphics_stage : public render_stage
{
public:
    enum class options : std::uint32_t {
        none = 0,
        depth_test = 1 << 0,
        depth_write = 1 << 1,
        depth_clamp = 1 << 2, // Flattens what is in front of the near plane, instead of cutting it
                              // off. Needs the feature of the same name.
    };

    using runtime_type = graphics_pass;

    explicit graphics_stage(std::string_view name)
        : render_stage(name, vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment)
    {
    }

    /// @brief Declares that this stage writes an image, after all that use `target`.
    /// @return The version for the stages that come after this one. Each version can be written
    /// once, because the next one takes its place in memory.
    image_version write(const image_version& target, load_op load)
    {
        return add_write(target, load);
    }

    [[nodiscard]] bool has_option(options opt) const noexcept;

    void set_options(options opts) noexcept;
    void clear_options(options opts) noexcept;

    /// @brief How the fragment shader output is combined with what is already there.
    void set_blend_attachment(const vk::PipelineColorBlendAttachmentState& blend)
    {
        blend_attachment_ = blend;
    }

    /// @brief The color for load_op::clear.
    void set_clear_color(const std::array<float, 4>& color) noexcept { clear_color_ = color; }

    /// @brief Sets a function that records the draw commands of this stage.
    /// @details It is called while rendering to the images that the stage writes, with the pipeline
    /// and the vertex and index buffers bound. The viewport and the scissor cover the images, and
    /// the scissor may be reduced.
    /// Depth is written according to the options, which may be overridden as well.
    void set_on_record(std::function<void(const graphics_pass&, const vk::raii::CommandBuffer&)> fn)
    {
        on_record_ = std::move(fn);
    }

    /// @brief Sets a function that creates what on_record needs beyond the pipeline of the graph.
    /// @details It is called at first, and whenever the formats of the images have changed, while
    /// the device is idle.
    void set_on_create(std::function<void(const graphics_pass&)> fn) { on_create_ = std::move(fn); }

    /// @brief Which way the triangles turn that face the viewer. Clockwise by default; a reflection
    /// needs the opposite.
    void set_front_face(vk::FrontFace front) noexcept { front_face_ = front; }

    /// @brief Runs `sh` as part of the pipeline, which can have one shader of each type.
    /// @note `sh` must stay where it is for as long as the graph may be rebuilt.
    void add_shader(const shader& sh)
    {
        shaders_.emplace_back(vk::PipelineShaderStageCreateFlags{}, sh.type(), sh.handle(),
                              sh.entry_point().c_str());
    }

    [[nodiscard]] vk::raii::Pipeline build_graphics_pipeline(
        const device& dev, const node_list<buffer_resource>& res, vk::PipelineLayout layout,
        const attachment_formats& formats) const;

    /// @return The size of all the images that this stage writes
    [[nodiscard]] vk::Extent2D output_extent(std::span<const physical_image> images) const;

    /// @param res Their formats must be final
    [[nodiscard]] attachment_formats output_formats(const node_list<image_resource>& res) const;

private:
    friend class render_graph;

    std::vector<vk::PipelineShaderStageCreateInfo> shaders_;
    vk::PipelineColorBlendAttachmentState blend_attachment_;
    std::array<float, 4> clear_color_{0.0f, 0.0f, 0.0f, 1.0f};
    std::function<void(const graphics_pass&)> on_create_;
    std::function<void(const graphics_pass&, const vk::raii::CommandBuffer&)> on_record_;
    options options_ = options::none;
    vk::FrontFace front_face_ = vk::FrontFace::eClockwise;
};

export constexpr bool operator&(graphics_stage::options lhs, graphics_stage::options rhs) noexcept
{
    return (std::to_underlying(lhs) & std::to_underlying(rhs)) != 0;
}

export constexpr graphics_stage::options operator|(graphics_stage::options lhs,
                                                   graphics_stage::options rhs) noexcept
{
    return static_cast<graphics_stage::options>(std::to_underlying(lhs) | std::to_underlying(rhs));
}

export constexpr graphics_stage::options& operator|=(graphics_stage::options& lhs,
                                                     graphics_stage::options rhs)
{
    lhs = lhs | rhs;
    return lhs;
}

bool graphics_stage::has_option(options opt) const noexcept
{
    return options_ & opt;
}

void graphics_stage::set_options(options opts) noexcept
{
    options_ |= opts;
}

void graphics_stage::clear_options(options opts) noexcept
{
    options_ = static_cast<options>(std::to_underlying(options_) & ~std::to_underlying(opts));
}

// Unlike vertex and index buffers, these are bound through a descriptor
inline constexpr vk::BufferUsageFlags descriptor_buffer_usage =
    vk::BufferUsageFlagBits::eUniformBuffer | vk::BufferUsageFlagBits::eStorageBuffer;

template <typename... Ts> struct type_list_t {};

template <typename List> struct runtime_type_list;
template <typename... Ts> struct runtime_type_list<type_list_t<Ts...>> {
    using type = type_list_t<typename Ts::runtime_type...>;
};
template <typename List> using runtime_type_list_t = typename runtime_type_list<List>::type;

// storage_tuple_t<Vec, type_list_t<Ts...>> -> tuple<Vec<Ts>...>
template <template <typename> typename Vec, typename List> struct storage_tuple;
template <template <typename> typename Vec, typename... Ts>
struct storage_tuple<Vec, type_list_t<Ts...>> {
    using type = std::tuple<Vec<Ts>...>;
};
template <template <typename> typename Vec, typename List>
using storage_tuple_t = typename storage_tuple<Vec, List>::type;

// contains<T, type_list_t<...>>
template <typename T, typename List> struct contains;
template <typename T, typename... Ts>
struct contains<T, type_list_t<Ts...>> : std::bool_constant<(std::same_as<T, Ts> || ...)> {};
template <typename T, typename List> inline constexpr bool contains_v = contains<T, List>::value;

/// @brief Orders the stages of a frame by what they read and write, and synchronizes them.
export class [[nodiscard("render_graph must be kept alive while rendering frames")]] render_graph
{
private:
    // Each type must map to a unique runtime_type
    using node_types_t = type_list_t<image_resource, buffer_resource, texture_resource,
                                     graphics_stage, compute_stage>;

    // One type parameter only, which leaves room for a custom allocator
    template <typename T> using storage_t = std::vector<T>;

public:
    /// @brief Constructs a node of type T, which stays where it is for as long as the graph exists.
    template <typename T, typename... Args>
    [[nodiscard]] T& add(Args&&... args)
        requires contains_v<T, node_types_t>
    {
        auto& list = nodes<T>();
        T& node = list.emplace_back(std::forward<Args>(args)...);
        if constexpr (std::derived_from<T, render_resource>) {
            node.index_ = static_cast<std::uint32_t>(list.size() - 1);
        }
        return node;
    }

    /// @brief Creates the Vulkan objects of all the nodes.
    void compile(const device& dev, const swapchain& swapch)
    {
        // Goes first, because nothing else makes sense if the graph is malformed
        sort_stages();
        instantiate(dev, swapch);
    }

    /// @brief Recreates the images that depend on the swapchain, and points the descriptors to
    /// them. Everything else stays, unless the format of the swapchain has changed.
    /// @note The device must be idle.
    void rebuild_swapchain_targets(const device& dev, const swapchain& swapch);

    /// @brief Records all the stages of a frame.
    /// @details The swapchain image is expected to become available in the color attachment output
    /// stage, and is left ready for presentation.
    /// @param dev The device the graph was compiled for
    /// @param image_index From swapchain::acquire_next_image_index
    /// @param frame Must be recording already; it isn't submitted
    void render(const device& dev, std::uint32_t image_index, frame_context& frame);

    /// @brief How long the stages took when `frame` was last rendered, in execution order.
    /// @details A stage starts when the one before it ends, so they add up to the whole frame,
    /// apart from uploads. One that was left out takes no time.
    /// @param frame After wait(), and before its next recording
    /// @return Nothing if nothing has been rendered yet, or if the GPU can't tell the time
    [[nodiscard]] std::vector<stage_time> stage_times(const frame_context& frame) const;

    /// @brief The Vulkan side of a buffer, for commands that take one, such as indirect draws.
    /// @details Only for use while recording a stage that reads `buf`, because an upload may
    /// replace the buffer.
    [[nodiscard]] vk::Buffer buffer(const buffer_version& buf) const
    {
        return runtime<buffer_resource>()[buf.index()].buffer->handle();
    }

    /// @brief The current size of an image, which may depend on the swapchain.
    [[nodiscard]] vk::Extent2D extent(const image_version& img) const
    {
        return runtime<image_resource>()[img.index()].extent();
    }

private:
    template <typename T> using runtime_storage_t = storage_t<typename T::runtime_type>;

    template <typename T> node_list<T>& nodes() noexcept { return std::get<node_list<T>>(nodes_); }
    template <typename T> const node_list<T>& nodes() const noexcept
    {
        return std::get<node_list<T>>(nodes_);
    }
    template <typename T> runtime_storage_t<T>& runtime() noexcept
    {
        return std::get<runtime_storage_t<T>>(runtime_);
    }
    template <typename T> const runtime_storage_t<T>& runtime() const noexcept
    {
        return std::get<runtime_storage_t<T>>(runtime_);
    }

    template <typename T> runtime_storage_t<T>& reset_runtime() noexcept
    {
        using vec_t = runtime_storage_t<T>;
        vec_t& res = std::get<vec_t>(runtime_);
        res.clear();
        res.reserve(nodes<T>().size());
        return res;
    }

    /// @brief All the stages: first the graphics stages by their index, then the compute stages.
    [[nodiscard]] storage_t<const render_stage*> stages() const;

    /// @brief Fills in io_, uses_ and order_.
    void sort_stages();
    [[nodiscard]] std::logic_error describe(const order_error& error) const;

    /// @brief Finds out what the current frame needs.
    /// @return For each element of stages() a bit for each of its writes, or zero to leave it out
    [[nodiscard]] std::vector<std::uint32_t> needed_writes() const;

    /// @brief Creates a buffer for the data that is scheduled, or that stages write.
    static void allocate_buffer(const device& dev, const buffer_resource& buf,
                                physical_buffer& physical);

    /// @brief Records the copies for all the data that is scheduled.
    void upload(const device& dev, frame_context& frame);

    [[nodiscard]] access_state& state_of(const resource_ref& r);
    [[nodiscard]] std::span<const resource_ref> neighbors_of(const resource_ref& r) const;

    /// @brief What a stage does with its resources: first the reads, and then the writes.
    [[nodiscard]] std::vector<resource_use> uses_of(const render_stage& stage) const;

    /// @brief Makes sure that the buffers and textures that a stage reads exist, and have contents.
    void check_uploads(const render_stage& stage) const;

    /// @brief Records all of them with one command.
    void record_barriers(std::span<const barrier> barriers, std::uint32_t image_index,
                         const vk::raii::CommandBuffer& cmd_buf) const;

    /// @param needed_writes A bit for each image that has to be stored
    void record_graphics_stage(std::size_t index, std::uint32_t needed_writes,
                               std::uint32_t image_index,
                               const vk::raii::CommandBuffer& cmd_buf) const;
    void record_compute_stage(std::size_t index, const vk::raii::CommandBuffer& cmd_buf) const;

    void instantiate(const device& dev, const swapchain& swapch);

    /// @brief Creates the images, apart from those that persist, and exist already.
    void create_images(const device& dev, const swapchain& swapch);

    /// @brief Brings the graphics passes up to date with the images that they write.
    void update_graphics_passes(const device& dev);

    [[nodiscard]] descriptor_contents collect_descriptors(const render_stage& stage) const
    {
        return stage.collect_descriptors(nodes<buffer_resource>(), runtime<buffer_resource>(),
                                         runtime<texture_resource>(), nodes<image_resource>(),
                                         runtime<image_resource>());
    }

private:
    storage_tuple_t<node_list, node_types_t> nodes_;
    // Images that aren't needed at the same time share memory, which has to outlive them
    storage_t<shared_image_memory> image_memory_;
    storage_tuple_t<storage_t, runtime_type_list_t<node_types_t>> runtime_;

    storage_t<stage_io> io_;                    // Of stages()
    storage_t<std::vector<resource_use>> uses_; // Likewise
    // Indices into stages() in execution order. The stages themselves stay put.
    storage_t<std::size_t> order_;
};

} // namespace gdemo
