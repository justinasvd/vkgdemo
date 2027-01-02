// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <SDL3/SDL.h>

#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_vulkan.h>
#include <imgui.h>

export module gdemo:debug_ui;

import :window;
import :device;
import :instance;
import :render_graph;

namespace gdemo
{

/// @brief Draws Dear ImGui on top of a frame.
/// @details ImGui keeps its state in a global, so there can be only one of these. Its backends
/// bring their own pipeline, buffers and textures, which the render graph knows nothing about.
/// That also means that it has to go while the window and the device are still there.
export class [[nodiscard("debug_ui owns GPU resources and must not be discarded")]] debug_ui
{
public:
    /// @param frames_in_flight At least 2
    debug_ui(const window& win, const instance& inst, const device& dev,
             std::uint32_t frames_in_flight);

    /// @brief Adds the stage that draws what was built last.
    /// @return The picture with the UI on top
    [[nodiscard]] image_version add_stages(render_graph& graph, const image_version& picture);

    /// @brief Has to see all the events, even while the UI is hidden.
    void process_event(const SDL_Event& event)
    {
        ImGui_ImplSDL3_ProcessEvent(&event);
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            // The button may come up where we can't see it. ImGui would clear this by itself when a
            // frame begins, but there are no frames while the window is minimized.
            ImGui::GetIO().ClearInputMouse();
        }
    }

    /// @brief Whether the left button is held since a click outside of the UI.
    /// @details As of the last frame that was built. ImGui keeps track of where a click began, so
    /// this doesn't change when the mouse moves across the UI.
    [[nodiscard]] bool is_dragging_outside() const
    {
        return ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::GetIO().WantCaptureMouse;
    }

    /// @brief Whether text is being typed into the UI.
    /// @details WantCaptureKeyboard is also set while a slider is dragged, which has no use for the
    /// keys. This way one can move around and tune something at the same time.
    [[nodiscard]] bool wants_keyboard() const { return ImGui::GetIO().WantTextInput; }

    void toggle() noexcept { is_visible_ = !is_visible_; }

    /// @brief Builds the UI of a frame.
    /// @param contents Calls ImGui. It is skipped while the UI is hidden.
    template <std::invocable Contents> void build(Contents&& contents)
    {
        // Hidden or not, so that ImGui keeps track of the input
        begin_frame();
        if (is_visible_) {
            std::invoke(std::forward<Contents>(contents));
        }
        ImGui::Render();
    }

private:
    /// @note The device must be idle.
    static void create_pipeline(const vk::PipelineRenderingCreateInfo& formats);

    static void record(vk::CommandBuffer cmd_buf, vk::Extent2D extent);

    static void begin_frame();

    struct context_deleter {
        static void operator()(ImGuiContext* p) noexcept { ImGui::DestroyContext(p); }
    };

    struct platform_backend {
        explicit platform_backend(const window& win);
        ~platform_backend() { ImGui_ImplSDL3_Shutdown(); }
        platform_backend(const platform_backend&) = delete;
        platform_backend& operator=(const platform_backend&) = delete;
    };

    struct renderer_backend {
        renderer_backend(const instance& inst, const device& dev, std::uint32_t frames_in_flight);
        ~renderer_backend();
        renderer_backend(const renderer_backend&) = delete;
        renderer_backend& operator=(const renderer_backend&) = delete;

        const device& device_;
    };

    std::unique_ptr<ImGuiContext, context_deleter> context_;
    platform_backend platform_;
    renderer_backend renderer_;
    bool is_visible_ = true;
};

// SPIR-V is a stream of 32-bit words
alignas(std::uint32_t) static constexpr unsigned char debug_ui_frag_code[] = {
// clang-format off: see level_shaders.cppm
#embed <debug_ui.frag.spv>
    // clang-format on
};

/// @brief Makes the UI readable on top of anything: white on black, with green controls.
static void set_high_contrast(ImGuiStyle& style)
{
    // Opaque, because blending is linear: even 5% of a white wall would turn this dark grey
    static constexpr ImVec4 background{0.0f, 0.0f, 0.0f, 1.0f};
    static constexpr ImVec4 frame{0.15f, 0.15f, 0.15f, 1.0f};
    static constexpr ImVec4 frame_hovered{0.25f, 0.25f, 0.25f, 1.0f};
    // Dark enough for the value of a slider to be readable in front of its grab
    static constexpr ImVec4 accent{0.0f, 0.5f, 0.0f, 1.0f};
    static constexpr ImVec4 accent_hovered{0.0f, 0.55f, 0.0f, 1.0f};

    style.WindowBorderSize = 0.0f;
    style.FrameBorderSize = 1.0f;

    const auto set = [&style](ImVec4 color, std::initializer_list<ImGuiCol> which) {
        for (const ImGuiCol i : which) {
            style.Colors[i] = color;
        }
    };
    set({1.0f, 1.0f, 1.0f, 1.0f}, {ImGuiCol_Text});
    set({0.6f, 0.6f, 0.6f, 1.0f}, {ImGuiCol_Border});
    set(background,
        {ImGuiCol_WindowBg, ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed});
    set(frame, {ImGuiCol_FrameBg});
    set(frame_hovered, {ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive});
    set(accent, {ImGuiCol_SliderGrab, ImGuiCol_Button});
    set(accent_hovered, {ImGuiCol_SliderGrabActive, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive});
}

// In pixels, before the scale of the display. Everything else in the UI grows along with it.
static constexpr float font_size = 20.0f;

[[nodiscard]] static ImGuiContext* create_context(const window& win)
{
    IMGUI_CHECKVERSION();
    ImGuiContext* context = ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr; // Don't litter the working directory

    ImGuiStyle& style = ImGui::GetStyle();
    set_high_contrast(style);
    // Zero if it fails
    if (const float scale = SDL_GetWindowDisplayScale(win.handle()); scale > 0.0f) {
        style.FontScaleDpi = scale;
    }
    style.FontSizeBase = font_size;
    static constexpr float default_font_size = 13.0f; // What the sizes in the style are made for
    style.ScaleAllSizes(style.FontScaleDpi * font_size / default_font_size);
    return context;
}

debug_ui::platform_backend::platform_backend(const window& win)
{
    if (!ImGui_ImplSDL3_InitForVulkan(win.handle())) {
        throw std::runtime_error{"Could not initialize the SDL backend of ImGui"};
    }
}

debug_ui::renderer_backend::renderer_backend(const instance& inst, const device& dev,
                                             std::uint32_t frames_in_flight)
    : device_(dev)
{
    // Does nothing if the Vulkan loader is linked
    const auto load = [](const char* name, void* user_data) {
        const auto& inst = *static_cast<const instance*>(user_data);
        return inst.dispatcher()->vkGetInstanceProcAddr(inst.handle(), name);
    };
    if (!ImGui_ImplVulkan_LoadFunctions(instance::required_api_version, load,
                                        const_cast<instance*>(&inst))) {
        throw std::runtime_error{"Could not load the Vulkan functions that ImGui needs"};
    }

    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = instance::required_api_version;
    info.Instance = inst.handle();
    info.PhysicalDevice = *dev.physical_device();
    info.Device = *dev.handle();
    info.QueueFamily = dev.graphics_queue_family_index();
    info.Queue = *dev.graphics_queue();
    info.DescriptorPoolSize = IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE;
    // These only tell how many frames have to be over before a buffer can be used again
    info.MinImageCount = frames_in_flight;
    info.ImageCount = frames_in_flight;
    info.UseDynamicRendering = true;
    info.CheckVkResultFn = [](VkResult rc) {
        if (rc < 0) {
            throw std::system_error{vk::make_error_code(std::bit_cast<vk::Result>(rc)), "ImGui"};
        }
    };
    info.CustomShaderFragCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof(debug_ui_frag_code),
        .pCode = reinterpret_cast<const std::uint32_t*>(debug_ui_frag_code),
    };
    if (!ImGui_ImplVulkan_Init(&info)) {
        throw std::runtime_error{"Could not initialize the Vulkan backend of ImGui"};
    }
}

debug_ui::renderer_backend::~renderer_backend()
{
    device_.handle().waitIdle(); // Frames in flight may still use its buffers
    ImGui_ImplVulkan_Shutdown();
}

debug_ui::debug_ui(const window& win, const instance& inst, const device& dev,
                   std::uint32_t frames_in_flight)
    : context_(create_context(win))
    , platform_(win)
    , renderer_(inst, dev, frames_in_flight)
{
}

image_version debug_ui::add_stages(render_graph& graph, const image_version& picture)
{
    auto stage = graph.add<graphics_stage>("debug ui");
    stage->set_on_create(
        [](const graphics_pass& pass) { create_pipeline(pass.formats.create_info()); });
    stage->set_on_record([](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
        record(*cmd_buf, pass.extent);
    });
    return stage->write(picture, load_op::load);
}

void debug_ui::create_pipeline(const vk::PipelineRenderingCreateInfo& formats)
{
    ImGui_ImplVulkan_PipelineInfo info{};
    info.PipelineRenderingCreateInfo = formats;
    ImGui_ImplVulkan_CreateMainPipeline(&info);
}

void debug_ui::begin_frame()
{
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void debug_ui::record(vk::CommandBuffer cmd_buf, vk::Extent2D extent)
{
    ImDrawData* data = ImGui::GetDrawData();
    if (data == nullptr) {
        return; // Nothing has been built yet
    }
    // The window may have been resized since the swapchain was created, and nothing may be drawn
    // outside of the render area
    data->DisplaySize = {static_cast<float>(extent.width) / data->FramebufferScale.x,
                         static_cast<float>(extent.height) / data->FramebufferScale.y};
    ImGui_ImplVulkan_RenderDrawData(data, cmd_buf);
}

} // namespace gdemo
