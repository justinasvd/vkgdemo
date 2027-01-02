// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:render_graph;

import :frame_context;
import :swapchain;
import :shader;
import :gpu_image;
import :pipeline;
import :stage_time;

namespace gdemo
{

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

    [[nodiscard]] const std::string& name() const { return name_; }
};

struct render_resource : named_resource {
    using named_resource::named_resource;
};

/// @brief How a resource was last used, or is about to be used.
struct access_state {
    vk::PipelineStageFlags2 stages;
    vk::AccessFlags2 access;
    vk::ImageLayout layout = vk::ImageLayout::eUndefined; // Not applicable to buffers
};

/// @brief Moves `cur` on to `next`.
/// @return The source scope of the barrier this requires, or nothing if no barrier is needed.
[[nodiscard]] constexpr std::optional<access_state> advance(access_state& cur,
                                                            const access_state& next) noexcept
{
    constexpr vk::AccessFlags2 write_mask =
        vk::AccessFlagBits2::eShaderWrite | vk::AccessFlagBits2::eColorAttachmentWrite |
        vk::AccessFlagBits2::eDepthStencilAttachmentWrite | vk::AccessFlagBits2::eTransferWrite;

    if (cur.layout != next.layout || ((cur.access | next.access) & write_mask)) {
        access_state src = std::exchange(cur, next);
        src.access &= write_mask;
        return src;
    }

    // Read after read. The last write has only been made visible to the readers seen so far.
    if ((cur.stages & next.stages) == next.stages && (cur.access & next.access) == next.access) {
        return std::nullopt;
    }
    const access_state src{cur.stages, vk::AccessFlagBits2::eMemoryWrite, cur.layout};
    cur.stages |= next.stages;
    cur.access |= next.access;
    return src;
}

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
    /// @param sampler Null if the image isn't sampled
    physical_image(gpu_image img, vk::Extent2D extent, vk::raii::Sampler sampler)
        : extent_(extent)
        , owned_(std::move(img))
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
    [[nodiscard]] vk::Sampler sampler() const noexcept { return *sampler_; }
    [[nodiscard]] vk::Extent2D extent() const noexcept { return extent_; }

    // Frames in flight share the images owned by the graph, so the state carries over, and the
    // first barrier of a frame also orders it after the previous frame.
    access_state state;

private:
    vk::Extent2D extent_;
    std::optional<gpu_image> owned_;
    vk::raii::Sampler sampler_{nullptr};
    std::vector<std::pair<vk::Image, vk::ImageView>> targets_;
};

/// @brief The Vulkan side of a texture_resource.
struct physical_texture {
    gpu_image image;
    vk::raii::Sampler sampler;
    access_state state;
};

/// @brief The descriptor sets of a stage.
struct stage_descriptors {
    vk::raii::DescriptorPool pool{nullptr};
    std::vector<vk::raii::DescriptorSetLayout> layouts; // Of set 0 and, with materials, of set 1
    vk::DescriptorSet resources;                        // Set 0; null if the stage binds nothing
    std::vector<vk::DescriptorSet> materials;           // Alternatives for set 1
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

    /// @brief Binds descriptor set 1.
    /// @param index From graphics_stage::add_material
    void bind_material(const vk::raii::CommandBuffer& cmd_buf, std::uint32_t index) const
    {
        cmd_buf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *layout, 1,
                                   descriptors.materials[index], {});
    }
};

export class buffer_resource : public render_resource
{
public:
    using runtime_type = physical_buffer;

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
        return {std::max(full.width >> halvings_, 1u), std::max(full.height >> halvings_, 1u)};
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
};

/// @brief An image that is filled by the CPU and sampled by stages.
/// @details Shaders always see a sampler2DArray, whatever the number of layers.
export class texture_resource : public render_resource
{
public:
    using runtime_type = physical_texture;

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

    [[nodiscard]] vk::Extent2D mip_extent(std::uint32_t mip) const noexcept
    {
        return {std::max(extent_.width >> mip, 1u), std::max(extent_.height >> mip, 1u)};
    }

    /// @brief Counts all the mip levels of all the layers.
    [[nodiscard]] std::size_t texel_count() const noexcept
    {
        std::size_t n = 0;
        for (std::uint32_t mip = 0; mip != mip_levels_; ++mip) {
            const auto [width, height] = mip_extent(mip);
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

export class render_graph;

/// @brief Refers to a node of a render_graph.
/// @details It holds an index and not a pointer, so that it survives reallocation of the nodes.
/// Only the graph can create one, and has to outlive it.
template <typename T> struct node_handle {
    T* operator->() { return ptr(); }
    const T* operator->() const { return ptr(); }

    T& operator*() { return get(); }
    const T& operator*() const { return get(); }

    static std::size_t kind() noexcept;
    std::size_t index() const noexcept { return index_; }

private:
    friend class render_graph;

    node_handle(render_graph& c, std::size_t idx) noexcept
        : ref_(std::addressof(c))
        , index_(idx)
    {
    }

    T& get() const;
    T* ptr() const { return std::addressof(get()); }

private:
    render_graph* ref_;
    std::size_t index_;
};

/// @brief What a resource holds between two writes.
/// @details A write takes one version and returns the next. Who reads or writes which version is
/// what orders the stages, not the order in which they are declared.
template <typename T> class resource_version
{
public:
    /// @brief What the resource holds before any stage has written it. In a buffer, that is what
    /// was uploaded, or else what the previous frame has left there.
    resource_version(const node_handle<T>& res) noexcept // NOLINT(google-explicit-constructor)
        : index_(static_cast<std::uint32_t>(res.index()))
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

/// @brief What a stage finds in an image that it is about to write.
export enum class load_op {
    discard, // Nothing in particular, for stages that cover all of it
    clear,   // The clear color, or the farthest depth
    load,    // What the previous writer has left there
};

/// @brief A node that does work, as opposed to the resources it reads and writes.
class render_stage : public named_resource
{
protected:
    friend class render_graph;

    /// @brief A resource_version of any type of resource.
    struct resource_ref {
        std::size_t kind;
        std::uint32_t index;
        std::uint32_t version = 0;

        auto operator<=>(const resource_ref&) const = default;
    };

    struct resource_write {
        resource_ref target; // The version that gets replaced by the next one
        load_op load;
    };

    std::vector<resource_write> writes_;
    std::vector<resource_ref> reads_;

    std::unordered_map<std::size_t, std::uint32_t> buffer_bindings_;
    std::vector<std::pair<std::size_t, std::uint32_t>> texture_bindings_;
    std::vector<std::pair<std::size_t, std::uint32_t>> image_bindings_;
    std::vector<std::size_t> materials_;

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
        writes_.emplace_back(resource_ref{node_handle<T>::kind(), target.index(), target.number()},
                             load);
        return target.next();
    }

    [[nodiscard]] vk::raii::PipelineLayout build_pipeline_layout(
        const device& dev, std::span<const vk::raii::DescriptorSetLayout> set_layouts) const;
    [[nodiscard]] stage_descriptors build_descriptors(
        const device& dev, std::span<const buffer_resource> buffers,
        std::span<const physical_buffer> physical_buffers,
        std::span<const physical_texture> physical_textures, std::span<const image_resource> images,
        std::span<const physical_image> physical_images) const;

public:
    /// @brief Declares that this stage reads `res`, before it is written again.
    template <typename T>
    void read(const resource_version<T>& res)
        requires std::derived_from<T, render_resource>
    {
        reads_.emplace_back(node_handle<T>::kind(), res.index(), res.number());
    }

    /// @overload
    template <typename T>
    void read(const node_handle<T>& res)
        requires std::derived_from<T, render_resource>
    {
        read(resource_version<T>{res});
    }

    /// @brief Makes `buffer` available to the shaders as `binding`.
    /// @details For uniform and storage buffers, `binding` is in descriptor set 0. The stage also
    /// has to declare that it reads or writes the buffer.
    void bind_buffer(const node_handle<buffer_resource>& buffer, std::uint32_t binding)
    {
        buffer_bindings_.emplace(buffer.index(), binding);
    }

    /// @brief Samples `tex` through `binding` in descriptor set 0. Implies read().
    void bind_texture(const node_handle<texture_resource>& tex, std::uint32_t binding)
    {
        read(tex);
        texture_bindings_.emplace_back(tex.index(), binding);
    }

    /// @brief Samples what other stages have drawn, through `binding` in descriptor set 0. Implies
    /// read().
    /// @details Shaders see a sampler2D, which doesn't repeat, or what image_resource::compare()
    /// says. The image has to be created with vk::ImageUsageFlagBits::eSampled.
    void bind_texture(const image_version& img, std::uint32_t binding)
    {
        read(img);
        image_bindings_.emplace_back(img.index(), binding);
    }

    /// @brief Makes `range` available to the shaders. Each call needs stage flags of its own.
    void add_push_constant_range(const vk::PushConstantRange& range)
    {
        push_constant_ranges_.push_back(range);
    }

    /// @brief Leaves this stage out of the frames for which `fn` returns false.
    /// @details What it would have written keeps what it holds, which is nothing in particular for
    /// an image that no stage has written yet. Its place in the order stays the same.
    void set_condition(std::function<bool()> fn) { condition_ = std::move(fn); }

    /// @brief Replaces the name in render_graph::stage_times(), for stages that are parts of one
    /// effect.
    void time_as(std::string name) { timed_as_ = std::move(name); }
};

/// @brief Runs a compute shader, which fills buffers.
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
    /// and the vertex and index buffers bound. The scissor covers the images, and may be reduced.
    /// Depth is written according to the options, which may be overridden as well.
    void set_on_record(std::function<void(const graphics_pass&, const vk::raii::CommandBuffer&)> fn)
    {
        on_record_ = std::move(fn);
    }

    /// @brief Sets a function that creates what on_record needs beyond the pipeline of the graph.
    /// @details It is called whenever the formats of the images may have changed, while the device
    /// is idle.
    void set_on_create(std::function<void(const graphics_pass&)> fn) { on_create_ = std::move(fn); }

    /// @brief Adds `tex` to the textures that draw calls can choose from. Implies read().
    /// @details They take turns at binding 0 of descriptor set 1, which demands a lot less of the
    /// device than an array of samplers.
    /// @return The index for graphics_pass::bind_material
    std::uint32_t add_material(const node_handle<texture_resource>& tex)
    {
        read(tex);
        materials_.push_back(tex.index());
        return static_cast<std::uint32_t>(materials_.size() - 1);
    }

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
        const device& dev, std::span<const buffer_resource> res, vk::Extent2D extent,
        vk::PipelineLayout layout, const attachment_formats& formats) const;

    /// @return The size of all the images that this stage writes
    [[nodiscard]] vk::Extent2D output_extent(std::span<const physical_image> images) const;

    /// @param res Their formats must be final
    [[nodiscard]] attachment_formats output_formats(std::span<const image_resource> res) const;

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

vk::raii::PipelineLayout render_stage::build_pipeline_layout(
    const device& dev, std::span<const vk::raii::DescriptorSetLayout> set_layouts) const
{
    const auto handles = set_layouts |
                         std::views::transform([](const auto& layout) { return *layout; }) |
                         std::ranges::to<std::vector>();
    const vk::PipelineLayoutCreateInfo pipeline_layout_ci{
        {},
        static_cast<std::uint32_t>(handles.size()),
        handles.data(),
        static_cast<std::uint32_t>(push_constant_ranges_.size()),
        push_constant_ranges_.data(),
    };
    return dev.named(dev.handle().createPipelineLayout(pipeline_layout_ci), name());
}

// Unlike vertex and index buffers, these are bound through a descriptor
static constexpr vk::BufferUsageFlags descriptor_buffer_usage =
    vk::BufferUsageFlagBits::eUniformBuffer | vk::BufferUsageFlagBits::eStorageBuffer;

stage_descriptors render_stage::build_descriptors(
    const device& dev, std::span<const buffer_resource> buffers,
    std::span<const physical_buffer> physical_buffers,
    std::span<const physical_texture> physical_textures, std::span<const image_resource> images,
    std::span<const physical_image> physical_images) const
{
    const auto image_info = [&](std::size_t index) {
        const physical_texture& tex = physical_textures[index];
        return vk::DescriptorImageInfo{*tex.sampler, tex.image.view(),
                                       vk::ImageLayout::eShaderReadOnlyOptimal};
    };

    // The writes of set 0 point to the infos, so these must not move
    std::vector<vk::DescriptorSetLayoutBinding> bindings;
    std::vector<vk::WriteDescriptorSet> writes;
    std::vector<vk::DescriptorBufferInfo> buffer_infos;
    std::vector<vk::DescriptorImageInfo> image_infos;
    buffer_infos.reserve(buffer_bindings_.size());
    image_infos.reserve(texture_bindings_.size() + image_bindings_.size() + materials_.size());
    std::map<vk::DescriptorType, std::uint32_t> type_counts;

    const auto add_binding = [&](std::uint32_t binding, vk::DescriptorType type,
                                 const vk::DescriptorImageInfo* image,
                                 const vk::DescriptorBufferInfo* buffer) {
        bindings.emplace_back(binding, type, 1, shader_stages_);
        writes.emplace_back(nullptr, binding, 0, 1, type, image, buffer);
        ++type_counts[type];
    };
    for (const auto& [index, binding] : buffer_bindings_) {
        const buffer_resource& buf = buffers[index];
        if (!(buf.usage() & descriptor_buffer_usage)) {
            continue;
        }
        const auto is_buf = [index](const resource_ref& r) {
            return r.kind == node_handle<buffer_resource>::kind() && r.index == index;
        };
        if (std::ranges::none_of(reads_, is_buf) &&
            std::ranges::none_of(writes_, is_buf, &resource_write::target)) {
            throw std::logic_error{std::format("Stage '{}' binds buffer '{}', but isn't declared "
                                               "to read or write it",
                                               name(), buf.name())};
        }
        if (!physical_buffers[index].buffer) {
            throw std::logic_error{std::format("Buffer '{}' has no size; reserve it or schedule "
                                               "its data before compiling the graph",
                                               buf.name())};
        }
        add_binding(
            binding,
            buf.usage() & vk::BufferUsageFlagBits::eUniformBuffer
                ? vk::DescriptorType::eUniformBuffer
                : vk::DescriptorType::eStorageBuffer,
            nullptr,
            &buffer_infos.emplace_back(physical_buffers[index].buffer->handle(), 0, vk::WholeSize));
    }
    for (const auto& [index, binding] : texture_bindings_) {
        add_binding(binding, vk::DescriptorType::eCombinedImageSampler,
                    &image_infos.emplace_back(image_info(index)), nullptr);
    }
    for (const auto& [index, binding] : image_bindings_) {
        const physical_image& img = physical_images[index];
        if (!img.sampler()) {
            throw std::logic_error{std::format("Stage '{}' samples image '{}', which needs "
                                               "eSampled usage, and can't be the swapchain's",
                                               name(), images[index].name())};
        }
        add_binding(binding, vk::DescriptorType::eCombinedImageSampler,
                    &image_infos.emplace_back(img.sampler(), img.view(0),
                                              vk::ImageLayout::eShaderReadOnlyOptimal),
                    nullptr);
    }

    stage_descriptors res;
    if (bindings.empty() && materials_.empty()) {
        return res;
    }

    // Set 0 may be empty if there are only materials
    res.layouts.push_back(
        dev.named(dev.handle().createDescriptorSetLayout(vk::DescriptorSetLayoutCreateInfo{
                      {}, static_cast<std::uint32_t>(bindings.size()), bindings.data()}),
                  name()));
    if (!materials_.empty()) {
        const vk::DescriptorSetLayoutBinding binding{0, vk::DescriptorType::eCombinedImageSampler,
                                                     1, shader_stages_};
        res.layouts.push_back(dev.named(dev.handle().createDescriptorSetLayout(
                                            vk::DescriptorSetLayoutCreateInfo{{}, 1, &binding}),
                                        name()));
        type_counts[vk::DescriptorType::eCombinedImageSampler] +=
            static_cast<std::uint32_t>(materials_.size());
    }

    const auto pool_sizes = type_counts | std::views::transform([](const auto& entry) {
                                return vk::DescriptorPoolSize{entry.first, entry.second};
                            }) |
                            std::ranges::to<std::vector>();
    res.pool = dev.named(dev.handle().createDescriptorPool(vk::DescriptorPoolCreateInfo{
                             {},
                             static_cast<std::uint32_t>(materials_.size()) + 1,
                             static_cast<std::uint32_t>(pool_sizes.size()),
                             pool_sizes.data(),
                         }),
                         name());

    if (!bindings.empty()) {
        res.resources = dev.allocate_descriptor_set(*res.pool, *res.layouts[0], name());
        for (vk::WriteDescriptorSet& write : writes) {
            write.dstSet = res.resources;
        }
    }
    for (const std::size_t index : materials_) {
        const vk::DescriptorSet set =
            dev.allocate_descriptor_set(*res.pool, *res.layouts[1], name());
        res.materials.push_back(set);
        writes.emplace_back(set, 0, 0, 1, vk::DescriptorType::eCombinedImageSampler,
                            &image_infos.emplace_back(image_info(index)));
    }
    dev.handle().updateDescriptorSets(writes, {});
    return res;
}

vk::raii::Pipeline graphics_stage::build_graphics_pipeline(const device& dev,
                                                           std::span<const buffer_resource> res,
                                                           vk::Extent2D extent,
                                                           vk::PipelineLayout layout,
                                                           const attachment_formats& formats) const
{
    // Every vertex buffer that the stage reads gets a binding
    std::vector<vk::VertexInputAttributeDescription> attribute_bindings;
    std::vector<vk::VertexInputBindingDescription> vertex_bindings;
    for (const auto& [kind, index, version] : reads_) {
        if (kind != node_handle<buffer_resource>::kind()) {
            continue;
        }

        const buffer_resource& buf = res[index];
        if (!(buf.usage() & vk::BufferUsageFlagBits::eVertexBuffer)) {
            continue;
        }

        const auto it = buffer_bindings_.find(index);
        if (it == buffer_bindings_.end()) {
            throw std::logic_error{std::format("Stage '{}' reads vertex buffer '{}' without a "
                                               "binding",
                                               name(), buf.name())};
        }
        if (buf.element_size() == 0) {
            throw std::logic_error{std::format("Vertex buffer '{}' has no stride; schedule its "
                                               "data before compiling the graph",
                                               buf.name())};
        }

        // Locations are numbered across all the vertex buffers, in read() order
        for (vk::VertexInputAttributeDescription attribute : buf.vertex_attributes()) {
            attribute.location = static_cast<std::uint32_t>(attribute_bindings.size());
            attribute.binding = it->second;
            attribute_bindings.push_back(attribute);
        }
        vertex_bindings.emplace_back(it->second, buf.element_size(), vk::VertexInputRate::eVertex);
    }

    return create_graphics_pipeline(dev, attribute_bindings, vertex_bindings, shaders_,
                                    blend_attachment_, extent, layout, formats,
                                    {
                                        .depth_test = has_option(options::depth_test),
                                        .depth_clamp = has_option(options::depth_clamp),
                                        .front_face = front_face_,
                                    },
                                    name());
}

[[nodiscard]] static constexpr vk::AttachmentLoadOp to_vulkan(load_op op) noexcept
{
    switch (op) {
    case load_op::clear:
        return vk::AttachmentLoadOp::eClear;
    case load_op::load:
        return vk::AttachmentLoadOp::eLoad;
    case load_op::discard:
        break;
    }
    return vk::AttachmentLoadOp::eDontCare;
}

vk::Extent2D graphics_stage::output_extent(std::span<const physical_image> images) const
{
    std::optional<vk::Extent2D> res;
    for (const resource_write& write : writes_) {
        const vk::Extent2D extent = images[write.target.index].extent();
        if (res.value_or(extent) != extent) {
            throw std::logic_error{
                std::format("Stage '{}' writes images that differ in size", name())};
        }
        res = extent;
    }
    if (!res) {
        throw std::logic_error{std::format("Stage '{}' writes nothing", name())};
    }
    return *res;
}

attachment_formats graphics_stage::output_formats(std::span<const image_resource> res) const
{
    attachment_formats formats;
    bool has_depth = false;
    for (const resource_write& write : writes_) {
        const image_resource& img = res[write.target.index];
        if (!(img.usage() & vk::ImageUsageFlagBits::eDepthStencilAttachment)) {
            formats.color.push_back(img.format());
            continue;
        }

        if (std::exchange(has_depth, true)) {
            throw std::logic_error{
                std::format("Stage '{}' writes to more than one depth attachment", name())};
        }
        const vk::ImageAspectFlags aspect = image_aspect(img.format());
        if (aspect & vk::ImageAspectFlagBits::eDepth) {
            formats.depth = img.format();
        }
        if (aspect & vk::ImageAspectFlagBits::eStencil) {
            formats.stencil = img.format();
        }
    }
    return formats;
}

/// @brief Collects the barriers in front of a stage, to issue them with one command.
class barrier_batch
{
public:
    void add(access_state& cur, const access_state& next)
    {
        if (const auto src = advance(cur, next)) {
            memory_.srcStageMask |= src->stages;
            memory_.srcAccessMask |= src->access;
            memory_.dstStageMask |= next.stages;
            memory_.dstAccessMask |= next.access;
        }
    }

    void add(access_state& cur, const access_state& next, vk::Image image,
             vk::ImageAspectFlags aspect)
    {
        if (const auto src = advance(cur, next)) {
            images_.push_back(vk::ImageMemoryBarrier2{
                src->stages,
                src->access,
                next.stages,
                next.access,
                src->layout,
                next.layout,
                vk::QueueFamilyIgnored,
                vk::QueueFamilyIgnored,
                image,
                vk::ImageSubresourceRange{aspect, 0, vk::RemainingMipLevels, 0,
                                          vk::RemainingArrayLayers},
            });
        }
    }

    void record(const vk::raii::CommandBuffer& cmd_buf) const
    {
        const bool has_memory{memory_.dstStageMask};
        if (has_memory || !images_.empty()) {
            cmd_buf.pipelineBarrier2(vk::DependencyInfo{
                {},
                has_memory,
                &memory_,
                0,
                nullptr,
                static_cast<std::uint32_t>(images_.size()),
                images_.data(),
            });
        }
    }

private:
    vk::MemoryBarrier2 memory_; // Of all the buffers
    std::vector<vk::ImageMemoryBarrier2> images_;
};

/// @brief Where the shaders of a stage run.
[[nodiscard]] static constexpr vk::PipelineStageFlags2 pipeline_stages(
    vk::ShaderStageFlags shaders) noexcept
{
    vk::PipelineStageFlags2 stages;
    if (shaders & vk::ShaderStageFlagBits::eVertex) {
        stages |= vk::PipelineStageFlagBits2::eVertexShader;
    }
    if (shaders & vk::ShaderStageFlagBits::eFragment) {
        stages |= vk::PipelineStageFlagBits2::eFragmentShader;
    }
    if (shaders & vk::ShaderStageFlagBits::eCompute) {
        stages |= vk::PipelineStageFlagBits2::eComputeShader;
    }
    return stages;
}

/// @brief How a stage reads a buffer.
[[nodiscard]] static access_state read_state(vk::BufferUsageFlags usage,
                                             vk::ShaderStageFlags shaders) noexcept
{
    access_state state;
    if (usage & vk::BufferUsageFlagBits::eVertexBuffer) {
        state.stages |= vk::PipelineStageFlagBits2::eVertexInput;
        state.access |= vk::AccessFlagBits2::eVertexAttributeRead;
    }
    if (usage & vk::BufferUsageFlagBits::eIndexBuffer) {
        state.stages |= vk::PipelineStageFlagBits2::eVertexInput;
        state.access |= vk::AccessFlagBits2::eIndexRead;
    }
    if (usage & vk::BufferUsageFlagBits::eUniformBuffer) {
        state.stages |= pipeline_stages(shaders);
        state.access |= vk::AccessFlagBits2::eUniformRead;
    }
    if (usage & vk::BufferUsageFlagBits::eStorageBuffer) {
        state.stages |= pipeline_stages(shaders);
        state.access |= vk::AccessFlagBits2::eShaderRead;
    }
    if (usage & vk::BufferUsageFlagBits::eIndirectBuffer) {
        state.stages |= vk::PipelineStageFlagBits2::eDrawIndirect;
        state.access |= vk::AccessFlagBits2::eIndirectCommandRead;
    }
    return state;
}

/// @brief How a stage reads an image.
[[nodiscard]] static constexpr access_state sampled_state(vk::ShaderStageFlags shaders) noexcept
{
    return {pipeline_stages(shaders), vk::AccessFlagBits2::eShaderRead,
            vk::ImageLayout::eShaderReadOnlyOptimal};
}

/// @brief How a stage writes an image.
[[nodiscard]] static access_state attachment_state(vk::ImageUsageFlags usage) noexcept
{
    if (usage & vk::ImageUsageFlagBits::eDepthStencilAttachment) {
        return {
            vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                vk::PipelineStageFlagBits2::eLateFragmentTests,
            vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
            vk::ImageLayout::eDepthStencilAttachmentOptimal,
        };
    }
    return {
        vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite,
        vk::ImageLayout::eColorAttachmentOptimal,
    };
}

template <typename... Ts> struct type_list_t {};

template <typename List> struct runtime_type_list;
template <typename... Ts> struct runtime_type_list<type_list_t<Ts...>> {
    using type = type_list_t<typename Ts::runtime_type...>;
};
template <typename List> using runtime_type_list_t = typename runtime_type_list<List>::type;

// tuple_of_vectors<type_list<Ts...>> -> tuple<vector<Ts>...>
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

// index_in_type_list<T, type_list_t<...>>
template <typename T, typename List> struct index_in_type_list;
template <typename T, typename... Ts>
struct index_in_type_list<T, type_list_t<T, Ts...>> : std::integral_constant<std::size_t, 0> {};

template <typename T, typename U, typename... Ts>
struct index_in_type_list<T, type_list_t<U, Ts...>>
    : std::integral_constant<std::size_t, 1 + index_in_type_list<T, type_list_t<Ts...>>::value> {};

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
    /// @brief The index of T in node_types_t.
    template <typename T>
    static constexpr std::size_t type_index() noexcept
        requires contains_v<T, node_types_t>
    {
        return index_in_type_list<T, node_types_t>::value;
    }

    /// @brief Constructs a node of type T.
    /// @return A handle that stays valid for as long as the graph exists
    template <typename T, typename... Args>
    [[nodiscard]] node_handle<T> add(Args&&... args)
        requires contains_v<T, node_types_t>
    {
        auto& cont = nodes<T>();
        const std::size_t index = cont.size();
        cont.emplace_back(std::forward<Args>(args)...);
        return node_handle<T>{*this, index};
    }

    template <typename T> T& at(const node_handle<T>& h)
    {
        assert(h.ref_ == this);
        return nodes<T>()[h.index()];
    }

    /// @brief Creates the Vulkan objects of all the nodes.
    void compile(const device& dev, const swapchain& swapch)
    {
        // Goes first, because nothing else makes sense if the graph is malformed
        order_ = topological_sort();
        instantiate(dev, swapch);
    }

    /// @brief Recreates what depends on the swapchain, which excludes buffers, textures, and images
    /// that persist.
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
        return std::get<runtime_storage_t<buffer_resource>>(runtime_)[buf.index()].buffer->handle();
    }

private:
    template <typename T> using runtime_storage_t = storage_t<typename T::runtime_type>;

    template <typename T> storage_t<T>& nodes() noexcept { return std::get<storage_t<T>>(nodes_); }
    template <typename T> const storage_t<T>& nodes() const noexcept
    {
        return std::get<storage_t<T>>(nodes_);
    }
    template <typename T> runtime_storage_t<T>& runtime() noexcept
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

    /// @brief Sorts the stages with Kahn's algorithm.
    /// @return Indices into stages() in execution order. The stages stay put, as handles refer to
    /// them by index.
    [[nodiscard]] storage_t<std::size_t> topological_sort() const;

    /// @brief Creates a buffer for the data that is scheduled, or that stages write.
    static void allocate_buffer(const device& dev, const buffer_resource& buf,
                                physical_buffer& physical);

    /// @brief Records the copies for all the data that is scheduled.
    void upload(const device& dev, frame_context& frame);

    /// @brief Moves everything that a stage reads from its last state to the one required.
    void add_read_barriers(const render_stage& stage, std::uint32_t image_index,
                           barrier_batch& barriers);

    void record_graphics_stage(std::size_t index, std::uint32_t image_index,
                               const vk::raii::CommandBuffer& cmd_buf);
    void record_compute_stage(std::size_t index, std::uint32_t image_index,
                              const vk::raii::CommandBuffer& cmd_buf);

    void instantiate(const device& dev, const swapchain& swapch);

private:
    storage_tuple_t<storage_t, node_types_t> nodes_;
    storage_tuple_t<storage_t, runtime_type_list_t<node_types_t>> runtime_;

    // Indices into stages() in execution order
    storage_t<std::size_t> order_;
};

template <typename T> inline std::size_t node_handle<T>::kind() noexcept
{
    return render_graph::type_index<T>();
}

template <typename T> inline T& node_handle<T>::get() const
{
    return ref_->at(*this);
}

auto render_graph::stages() const -> storage_t<const render_stage*>
{
    storage_t<const render_stage*> res;
    static constexpr auto address = [](const auto& stage) { return &stage; };
    res.append_range(nodes<graphics_stage>() | std::views::transform(address));
    res.append_range(nodes<compute_stage>() | std::views::transform(address));
    return res;
}

auto render_graph::topological_sort() const -> storage_t<std::size_t>
{
    using resource_ref = render_stage::resource_ref;

    using stage_indices = storage_t<std::size_t>;

    const storage_t<const render_stage*> stages = this->stages();

    // Only images and buffers are written by stages. Textures are filled by schedule_upload().
    const auto resource_name = [this](const resource_ref& r) {
        return r.kind == type_index<image_resource>()
                   ? std::format("image '{}'", nodes<image_resource>()[r.index].name())
                   : std::format("buffer '{}'", nodes<buffer_resource>()[r.index].name());
    };

    // The stage that replaces each version
    std::map<resource_ref, std::size_t> writers;
    for (std::size_t s = 0; s != stages.size(); ++s) {
        for (const auto& [target, load] : stages[s]->writes_) {
            const auto [it, inserted] = writers.try_emplace(target, s);
            if (!inserted) {
                throw std::logic_error{std::format(
                    "Stages '{}' and '{}' write the same version of {}. One of them has to "
                    "write the version that the other one returns.",
                    stages[it->second]->name(), stages[s]->name(), resource_name(target))};
            }
        }
    }

    // Compute the indegrees of the stages
    storage_t<stage_indices> edges(stages.size());
    stage_indices indegree(stages.size(), 0);
    const auto add_edge = [&](std::size_t from, std::size_t to, const resource_ref& r) {
        if (from == to) {
            throw std::logic_error{std::format("Stage '{}' uses {} more than once",
                                               stages[from]->name(), resource_name(r))};
        }
        edges[from].push_back(to);
        ++indegree[to];
    };
    // Whoever uses a version comes after the stage that has made it
    const auto add_producer = [&](std::size_t s, const resource_ref& r) {
        const auto it = writers.find({r.kind, r.index, r.version - 1});
        if (it == writers.end()) {
            throw std::logic_error{std::format("Stage '{}' uses a version of {} that no stage of "
                                               "this graph has returned",
                                               stages[s]->name(), resource_name(r))};
        }
        add_edge(it->second, s, r);
    };

    for (std::size_t s = 0; s != stages.size(); ++s) {
        for (const auto& [target, load] : stages[s]->writes_) {
            if (target.version != 0) {
                add_producer(s, target);
            } else if (load == load_op::load && target.kind == type_index<image_resource>() &&
                       !nodes<image_resource>()[target.index].is_persistent()) {
                throw std::logic_error{std::format("Stage '{}' loads {}, which nothing has "
                                                   "written yet",
                                                   stages[s]->name(), resource_name(target))};
            }
        }
        for (const resource_ref& r : stages[s]->reads_) {
            if (r.version != 0) {
                add_producer(s, r);
            } else if (r.kind == type_index<image_resource>()) {
                throw std::logic_error{std::format("Stage '{}' reads {}, which nothing has "
                                                   "written yet",
                                                   stages[s]->name(), resource_name(r))};
            }
            // The next version overwrites this one, so it has to wait for the readers
            if (const auto it = writers.find(r); it != writers.end()) {
                add_edge(s, it->second, r);
            }
        }
    }

    // Start with the stages that depend on no others
    std::queue<std::size_t> q;
    for (std::size_t i = 0; i != indegree.size(); ++i) {
        if (indegree[i] == 0)
            q.push(i);
    }

    stage_indices order;
    order.reserve(stages.size());

    while (!q.empty()) {
        auto u = q.front();
        q.pop();

        order.push_back(u);

        for (auto v : edges[u]) {
            if (--indegree[v] == 0)
                q.push(v);
        }
    }

    if (order.size() < stages.size()) {
        // The ones that are left form at least one cycle
        std::vector<bool> in_order(stages.size(), false);
        for (std::size_t i : order)
            in_order[i] = true;

        auto unsortable =
            std::views::iota(std::size_t{}, stages.size()) |
            std::views::filter([&in_order](std::size_t n) { return !in_order[n]; }) |
            std::views::transform([&stages](std::size_t n) { return stages[n]->name(); });

        throw std::logic_error{
            std::format("Cycle detected in render graph; remaining stages: {}", unsortable)};
    }

    assert(order.size() == stages.size());

    spdlog::trace("Final stage order:");
    for (std::size_t i : order) {
        spdlog::trace("  - {}", stages[i]->name());
    }
    return order;
}

void render_graph::instantiate(const device& dev, const swapchain& swapch)
{
    // A frame has only one swapchain image to stand in for
    if (std::ranges::count_if(nodes<image_resource>(), [](const image_resource& img) {
            return img.is_bound_to_swapchain();
        }) > 1) {
        throw std::logic_error{"More than one image is backed by the swapchain"};
    }

    reset_runtime<image_resource>(); // Even those that persist
    auto& buffers = reset_runtime<buffer_resource>();
    buffers.resize(nodes<buffer_resource>().size());
    for (auto&& [buf, physical] : std::views::zip(nodes<buffer_resource>(), buffers)) {
        if (buf.has_pending_upload() || buf.reserved_size_ != 0) {
            allocate_buffer(dev, buf, physical);
        }
    }

    const float max_anisotropy =
        dev.enabled_device_features().samplerAnisotropy
            ? dev.physical_device().getProperties().limits.maxSamplerAnisotropy
            : 0.0f;
    auto& textures = reset_runtime<texture_resource>();
    for (const texture_resource& tex : nodes<texture_resource>()) {
        vk::SamplerCreateInfo sampler_ci{
            {},
            vk::Filter::eLinear,
            vk::Filter::eLinear,
            vk::SamplerMipmapMode::eLinear,
            tex.address_mode(),
            tex.address_mode(),
            tex.address_mode(),
        };
        sampler_ci.maxLod = vk::LodClampNone;
        sampler_ci.anisotropyEnable = max_anisotropy > 1.0f;
        sampler_ci.maxAnisotropy = std::min(max_anisotropy, 8.0f);

        textures.emplace_back(
            gpu_image{dev,
                      tex.format(),
                      vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst,
                      vk::SampleCountFlagBits::e1,
                      tex.extent(),
                      tex.name(),
                      {tex.mip_levels(), tex.layers(), vk::ImageViewType::e2DArray}},
            dev.named(dev.handle().createSampler(sampler_ci), tex.name()));
    }

    rebuild_swapchain_targets(dev, swapch);
}

/// @brief Creates the sampler for an image that stages draw to and sample.
/// @return Null if the image is never sampled
[[nodiscard]] static vk::raii::Sampler create_image_sampler(const device& dev,
                                                            const image_resource& img)
{
    if (!(img.usage() & vk::ImageUsageFlagBits::eSampled)) {
        return nullptr;
    }
    const vk::ImageAspectFlags aspect = image_aspect(img.format());
    if (aspect == (vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil)) {
        throw std::logic_error{std::format("Image '{}' can't be sampled, because it has both depth "
                                           "and stencil",
                                           img.name())};
    }

    // Not every device can filter depth
    const vk::FormatFeatureFlags features =
        dev.physical_device().getFormatProperties(img.format()).optimalTilingFeatures;
    const bool can_filter{features & vk::FormatFeatureFlagBits::eSampledImageFilterLinear};
    const vk::Filter filter = can_filter ? vk::Filter::eLinear : vk::Filter::eNearest;
    return dev.named(dev.handle().createSampler(vk::SamplerCreateInfo{
                         {},
                         filter,
                         filter,
                         vk::SamplerMipmapMode::eNearest,
                         vk::SamplerAddressMode::eClampToEdge,
                         vk::SamplerAddressMode::eClampToEdge,
                         vk::SamplerAddressMode::eClampToEdge,
                         0.0f,
                         false,
                         0.0f,
                         img.compare().has_value(),
                         img.compare().value_or(vk::CompareOp::eNever),
                     }),
                     img.name());
}

void render_graph::rebuild_swapchain_targets(const device& dev, const swapchain& swapch)
{
    auto old_images = std::exchange(runtime<image_resource>(), {});
    auto& images = reset_runtime<image_resource>();

    // Don't keep two sets of the others at a time
    for (auto&& [img, old] : std::views::zip(nodes<image_resource>(), old_images)) {
        if (!img.is_persistent()) {
            const auto unused = std::move(old);
        }
    }

    spdlog::trace("Allocating images:");
    for (auto& img : nodes<image_resource>()) {
        if (img.is_persistent() && images.size() < old_images.size()) {
            images.push_back(std::move(old_images[images.size()]));
            continue;
        }
        if (img.is_bound_to_swapchain()) {
            spdlog::trace("   - {} (swapchain target)", img.name());
            img.format(swapch.format());
            images.emplace_back(swapch);
            continue;
        }

        spdlog::trace("   - {}", img.name());
        if (img.format() == vk::Format::eUndefined) [[unlikely]] {
            throw std::logic_error{std::format("{} has undefined format", img.name())};
        }
        const vk::Extent2D extent = img.extent(swapch.extent());
        images.emplace_back(gpu_image{dev, img.format(), img.usage(), vk::SampleCountFlagBits::e1,
                                      extent, img.name()},
                            extent, create_image_sampler(dev, img));
    }

    auto& passes = reset_runtime<graphics_stage>();
    for (const graphics_stage& stage : nodes<graphics_stage>()) {
        auto descriptors =
            stage.build_descriptors(dev, nodes<buffer_resource>(), runtime<buffer_resource>(),
                                    runtime<texture_resource>(), nodes<image_resource>(), images);
        auto layout = stage.build_pipeline_layout(dev, descriptors.layouts);
        graphics_pass& pass = passes.emplace_back(std::move(descriptors), std::move(layout),
                                                  stage.output_formats(nodes<image_resource>()));
        pass.extent = stage.output_extent(images);

        if (!stage.shaders_.empty()) {
            pass.pipe = stage.build_graphics_pipeline(dev, nodes<buffer_resource>(), pass.extent,
                                                      *pass.layout, pass.formats);
        }

        if (stage.on_create_) {
            stage.on_create_(pass);
        }
    }

    auto& compute_passes = reset_runtime<compute_stage>();
    for (const compute_stage& stage : nodes<compute_stage>()) {
        if (stage.shader_ == nullptr) {
            throw std::logic_error{std::format("Stage '{}' has no shader", stage.name())};
        }
        auto descriptors =
            stage.build_descriptors(dev, nodes<buffer_resource>(), runtime<buffer_resource>(),
                                    runtime<texture_resource>(), nodes<image_resource>(), images);
        auto layout = stage.build_pipeline_layout(dev, descriptors.layouts);
        auto pipe = create_compute_pipeline(dev, *stage.shader_, *layout, stage.name());
        compute_passes.emplace_back(std::move(descriptors), std::move(layout), std::move(pipe));
    }
}

void render_graph::allocate_buffer(const device& dev, const buffer_resource& buf,
                                   physical_buffer& physical)
{
    physical.capacity = std::max(buf.data().size(), buf.reserved_size_);
    physical.needs_zeros = buf.reserved_size_ != 0;
    physical.buffer.emplace(dev.allocator(), physical.capacity,
                            buf.usage() | vk::BufferUsageFlagBits::eTransferDst,
                            memory_domain::device, buf.name());
    physical.state = {};
}

void render_graph::upload(const device& dev, frame_context& frame)
{
    // What vkCmdUpdateBuffer is limited to
    static constexpr std::size_t max_inline_update = 65536;

    static constexpr access_state copy_state{vk::PipelineStageFlagBits2::eAllTransfer,
                                             vk::AccessFlagBits2::eTransferWrite};
    static constexpr access_state texture_copy_state{vk::PipelineStageFlagBits2::eAllTransfer,
                                                     vk::AccessFlagBits2::eTransferWrite,
                                                     vk::ImageLayout::eTransferDstOptimal};

    const vk::raii::CommandBuffer& cmd_buf = frame.commands();
    barrier_batch barriers;
    for (auto&& [buf, physical] :
         std::views::zip(nodes<buffer_resource>(), runtime<buffer_resource>())) {
        if (!buf.has_pending_upload() && !physical.needs_zeros) {
            continue;
        }
        if (physical.capacity < buf.data().size()) {
            if (physical.buffer) {
                if (buf.usage() & descriptor_buffer_usage) {
                    throw std::logic_error{std::format(
                        "Buffer '{}' can't grow, because descriptor sets refer to it", buf.name())};
                }
                // Frames in flight may still be reading the old one
                frame.retire(std::move(*physical.buffer));
            }
            allocate_buffer(dev, buf, physical);
        }
        barriers.add(physical.state, copy_state);
    }
    for (auto&& [tex, physical] :
         std::views::zip(nodes<texture_resource>(), runtime<texture_resource>())) {
        if (!tex.pending_upload_data_.empty()) {
            barriers.add(physical.state, texture_copy_state, physical.image.image(),
                         image_aspect(tex.format()));
        }
    }
    barriers.record(cmd_buf);

    for (auto&& [buf, physical] :
         std::views::zip(nodes<buffer_resource>(), runtime<buffer_resource>())) {
        if (std::exchange(physical.needs_zeros, false)) {
            // An upload covers the start of it, if there is one
            const vk::DeviceSize offset = buf.data().size();
            if (offset < physical.capacity) {
                cmd_buf.fillBuffer(physical.buffer->handle(), offset, vk::WholeSize, 0);
            }
        }
        if (buf.has_pending_upload()) {
            const auto data = buf.data();
            if (!buf.repeats_upload_) {
                buf.pending_upload_data_ = {};
            }
            if (data.size() <= max_inline_update && data.size() % 4 == 0) {
                // Saves a staging buffer for small data that changes every frame
                cmd_buf.updateBuffer<std::byte>(physical.buffer->handle(), 0, data);
                continue;
            }
            cmd_buf.copyBuffer(frame.create_staging_buffer(data, buf.name()),
                               physical.buffer->handle(), vk::BufferCopy{0, 0, data.size()});
        }
    }

    std::vector<vk::BufferImageCopy> regions;
    for (auto&& [tex, physical] :
         std::views::zip(nodes<texture_resource>(), runtime<texture_resource>())) {
        const auto texels = std::exchange(tex.pending_upload_data_, {});
        if (texels.empty()) {
            continue;
        }

        const std::size_t texel_size = texels.size() / tex.texel_count();
        vk::DeviceSize offset = 0;
        regions.clear();
        for (std::uint32_t layer = 0; layer != tex.layers(); ++layer) {
            for (std::uint32_t mip = 0; mip != tex.mip_levels(); ++mip) {
                const auto [width, height] = tex.mip_extent(mip);
                regions.emplace_back(
                    offset, 0, 0,
                    vk::ImageSubresourceLayers{image_aspect(tex.format()), mip, layer, 1},
                    vk::Offset3D{}, vk::Extent3D{width, height, 1});
                offset += vk::DeviceSize{width} * height * texel_size;
            }
        }
        cmd_buf.copyBufferToImage(frame.create_staging_buffer(texels, tex.name()),
                                  physical.image.image(), texture_copy_state.layout, regions);
    }
}

void render_graph::add_read_barriers(const render_stage& stage, std::uint32_t image_index,
                                     barrier_batch& barriers)
{
    for (const auto& [kind, i, version] : stage.reads_) {
        if (kind == type_index<buffer_resource>()) {
            const buffer_resource& buf = nodes<buffer_resource>()[i];
            physical_buffer& physical = runtime<buffer_resource>()[i];
            if (!physical.buffer) {
                throw std::logic_error{std::format("Stage '{}' reads buffer '{}', which has never "
                                                   "been uploaded",
                                                   stage.name(), buf.name())};
            }
            barriers.add(physical.state, read_state(buf.usage(), stage.shader_stages_));
        } else if (kind == type_index<texture_resource>()) {
            const texture_resource& tex = nodes<texture_resource>()[i];
            physical_texture& physical = runtime<texture_resource>()[i];
            if (physical.state.layout == vk::ImageLayout::eUndefined) {
                throw std::logic_error{std::format("Stage '{}' samples texture '{}', which has "
                                                   "never been uploaded",
                                                   stage.name(), tex.name())};
            }
            barriers.add(physical.state, sampled_state(stage.shader_stages_),
                         physical.image.image(), image_aspect(tex.format()));
        } else {
            physical_image& img = runtime<image_resource>()[i];
            barriers.add(img.state, sampled_state(stage.shader_stages_), img.image(image_index),
                         image_aspect(nodes<image_resource>()[i].format()));
        }
    }
}

void render_graph::record_compute_stage(std::size_t index, std::uint32_t image_index,
                                        const vk::raii::CommandBuffer& cmd_buf)
{
    const compute_stage& stage = nodes<compute_stage>()[index];
    const compute_pass& pass = runtime<compute_stage>()[index];

    barrier_batch barriers;
    add_read_barriers(stage, image_index, barriers);
    for (const auto& [target, load] : stage.writes_) {
        barriers.add(runtime<buffer_resource>()[target.index].state,
                     {vk::PipelineStageFlagBits2::eComputeShader,
                      vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite});
    }
    barriers.record(cmd_buf);

    cmd_buf.bindPipeline(vk::PipelineBindPoint::eCompute, *pass.pipe);
    if (pass.descriptors.resources) {
        cmd_buf.bindDescriptorSets(vk::PipelineBindPoint::eCompute, *pass.layout, 0,
                                   pass.descriptors.resources, {});
    }
    if (stage.on_record_) {
        stage.on_record_(pass, cmd_buf);
    }
}

void render_graph::record_graphics_stage(std::size_t index, std::uint32_t image_index,
                                         const vk::raii::CommandBuffer& cmd_buf)
{
    const graphics_stage& stage = nodes<graphics_stage>()[index];
    const graphics_pass& pass = runtime<graphics_stage>()[index];

    barrier_batch barriers;
    add_read_barriers(stage, image_index, barriers);

    std::vector<vk::RenderingAttachmentInfo> colors;
    std::optional<vk::RenderingAttachmentInfo> depth; // And stencil
    for (const auto& [target, load] : stage.writes_) {
        const image_resource& node = nodes<image_resource>()[target.index];
        physical_image& img = runtime<image_resource>()[target.index];
        if (load != load_op::load) {
            // Discards what the previous writer, or the last frame, has left there
            img.state.layout = vk::ImageLayout::eUndefined;
        }
        barriers.add(img.state, attachment_state(node.usage()), img.image(image_index),
                     image_aspect(node.format()));

        vk::RenderingAttachmentInfo attachment{img.view(image_index), img.state.layout};
        attachment.loadOp = to_vulkan(load);
        attachment.storeOp = vk::AttachmentStoreOp::eStore;
        if (node.usage() & vk::ImageUsageFlagBits::eDepthStencilAttachment) {
            attachment.clearValue = vk::ClearDepthStencilValue{1.0f, 0};
            depth = attachment;
        } else {
            attachment.clearValue = vk::ClearColorValue{stage.clear_color_};
            colors.push_back(attachment);
        }
    }
    barriers.record(cmd_buf);

    cmd_buf.beginRendering(vk::RenderingInfo{
        {},
        vk::Rect2D{{}, pass.extent},
        1,
        0,
        static_cast<std::uint32_t>(colors.size()),
        colors.data(),
        pass.formats.depth != vk::Format::eUndefined ? &*depth : nullptr,
        pass.formats.stencil != vk::Format::eUndefined ? &*depth : nullptr,
    });

    if (*pass.pipe) {
        cmd_buf.bindPipeline(vk::PipelineBindPoint::eGraphics, *pass.pipe);
        cmd_buf.setScissor(0, vk::Rect2D{{}, pass.extent});
        cmd_buf.setDepthWriteEnable(stage.has_option(graphics_stage::options::depth_write));
    }
    if (pass.descriptors.resources) {
        cmd_buf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *pass.layout, 0,
                                   pass.descriptors.resources, {});
    }
    for (const auto& [kind, i, version] : stage.reads_) {
        if (kind != type_index<buffer_resource>()) {
            continue;
        }
        const buffer_resource& buf = nodes<buffer_resource>()[i];
        const vk::Buffer handle = runtime<buffer_resource>()[i].buffer->handle();
        if (buf.usage() & vk::BufferUsageFlagBits::eIndexBuffer) {
            cmd_buf.bindIndexBuffer(handle, 0,
                                    buf.element_size() == sizeof(std::uint16_t)
                                        ? vk::IndexType::eUint16
                                        : vk::IndexType::eUint32);
        }
        if (const auto it = stage.buffer_bindings_.find(i);
            it != stage.buffer_bindings_.end() &&
            buf.usage() & vk::BufferUsageFlagBits::eVertexBuffer) {
            cmd_buf.bindVertexBuffers(it->second, handle, vk::DeviceSize{0});
        }
    }
    if (stage.on_record_) {
        stage.on_record_(pass, cmd_buf);
    }

    cmd_buf.endRendering();
}

void render_graph::render(const device& dev, std::uint32_t image_index, frame_context& frame)
{
    frame.reserve_timestamps(dev, static_cast<std::uint32_t>(order_.size()) + 1);
    upload(dev, frame);

    // Chain the first use of the swapchain image to the semaphore wait of the submission
    for (physical_image& img : runtime<image_resource>()) {
        if (img.is_swapchain()) {
            img.state = {.stages = vk::PipelineStageFlagBits2::eColorAttachmentOutput};
        }
    }

    frame.write_timestamp();
    const auto all_stages = stages();
    const std::size_t graphics_count = nodes<graphics_stage>().size();
    for (std::size_t index : order_) {
        const auto& condition = all_stages[index]->condition_;
        if (!condition || condition()) {
            if (index < graphics_count) {
                record_graphics_stage(index, image_index, frame.commands());
            } else {
                record_compute_stage(index - graphics_count, image_index, frame.commands());
            }
        }
        frame.write_timestamp();
    }

    barrier_batch barriers;
    for (physical_image& img : runtime<image_resource>()) {
        if (img.is_swapchain()) {
            barriers.add(img.state,
                         {vk::PipelineStageFlagBits2::eNone, {}, vk::ImageLayout::ePresentSrcKHR},
                         img.image(image_index), vk::ImageAspectFlagBits::eColor);
        }
    }
    barriers.record(frame.commands());
}

std::vector<stage_time> render_graph::stage_times(const frame_context& frame) const
{
    return std::views::zip_transform(
               [stages = stages()](std::size_t index, std::chrono::duration<double> time) {
                   const render_stage& stage = *stages[index];
                   return stage_time{stage.timed_as_.empty() ? stage.name() : stage.timed_as_,
                                     time};
               },
               order_, frame.timestamp_intervals()) |
           std::ranges::to<std::vector>();
}

} // namespace gdemo
