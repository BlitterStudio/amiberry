#pragma once

/*
 * vulkan_renderer.h - Vulkan backend implementation of IRenderer
 *
 * Phase 2: Vulkan initialization, device selection, and swapchain creation.
 * No actual rendering yet — this provides the Vulkan context lifecycle.
 *
 * Copyright 2026 Dimitris Panokostas
 */

#ifdef USE_VULKAN

#include "irenderer.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <array>
#include <vector>
#include <string>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>

struct VmaAllocator_T;
using VmaAllocator = VmaAllocator_T*;
struct VmaAllocation_T;
using VmaAllocation = VmaAllocation_T*;

class VulkanRenderer : public IRenderer {
public:
	VulkanRenderer() = default;
	~VulkanRenderer() override;

	// Context lifecycle
	bool init_context(SDL_Window* window) override;
	void destroy_context() override;
	bool has_context() const override;

	// Window creation support
	SDL_WindowFlags get_window_flags() const override;
	bool set_context_attributes(int mode) override;
	bool create_platform_renderer(AmigaMonitor* mon) override;
	void destroy_platform_renderer(AmigaMonitor* mon) override;

	// Texture / shader allocation (Phase 2: stubs)
	bool alloc_texture(int monid, int w, int h) override;
	void set_scaling(int monid, const uae_prefs* p, int w, int h) override;
	// The render thread does not yet expose geometry for the captured FrameSlot.
	bool supports_actionable_screenshot() const override { return false; }

	// VSync
	void update_vsync(int monid) override;

	// Frame rendering (Phase 2: stubs)
	bool render_frame(int monid, int mode, int immediate) override;
	bool present_frame(int monid, int mode) override;
	bool needs_present_retry() const override { return m_present_retry_needed.load(std::memory_order_acquire); }

	// Input coordinate translation
	void get_gfx_offset(int monid, float src_w, float src_h, float src_x, float src_y,
		float* dx, float* dy, float* mx, float* my) override;

	// Drawable size query
	void get_drawable_size(SDL_Window* w, int* width, int* height) override;

	// Shader management
	void destroy_shaders() override;
	void clear_shader_cache() override;
	bool has_valid_shader() const override;
	bool has_active_shader(int monid) const override;

	// Overlay rendering
	void sync_osd_texture(int monid, int led_width, int led_height) override;
	void render_osd(int monid, int x, int y, int w, int h) override;
	void render_bezel(int x, int y, int w, int h) override;
	void render_software_cursor(int monid, int x, int y, int w, int h) override;
	void render_vkbd(int monid) override;
	void render_onscreen_joystick(int monid) override;
	void destroy_bezel() override;
	void update_custom_bezel() override;
	BezelHoleInfo get_bezel_hole_info() const override;

	// Cleanup of window-associated resources
	void close_hwnds_cleanup(AmigaMonitor* mon) override;

	// GUI context transitions
	void prepare_gui_sharing(AmigaMonitor* mon) override;
	void restore_emulation_context(SDL_Window* window) override;

	// --- Vulkan handle accessors (for ImGui Vulkan backend) ---
	VkInstance get_vk_instance() const { return m_instance; }
	VkPhysicalDevice get_vk_physical_device() const { return m_physical_device; }
	VkDevice get_vk_device() const { return m_device; }
	uint32_t get_vk_graphics_queue_family() const { return m_graphics_queue_family; }
	VkQueue get_vk_graphics_queue() const { return m_graphics_queue; }
	VkRenderPass get_vk_render_pass() const { return m_render_pass; }
	uint32_t get_vk_min_image_count() const { return 2; }
	uint32_t get_vk_image_count() const { return static_cast<uint32_t>(m_swapchain_images.size()); }

	// ImGui Vulkan rendering support
	bool create_imgui_descriptor_pool();
	void cleanup_imgui_descriptor_pool();
	VkDescriptorPool get_imgui_descriptor_pool() const { return m_imgui_descriptor_pool; }
	void set_imgui_init_image_count(uint32_t count) { m_imgui_init_image_count = count; }
	bool render_gui_frame(void* draw_data_ptr);

private:
	// --- Vulkan core handles ---
	VkInstance m_instance = VK_NULL_HANDLE;
	VkSurfaceKHR m_surface = VK_NULL_HANDLE;
	VkPhysicalDevice m_physical_device = VK_NULL_HANDLE;
	VkDevice m_device = VK_NULL_HANDLE;
	VkQueue m_graphics_queue = VK_NULL_HANDLE;
	VkQueue m_present_queue = VK_NULL_HANDLE;
	uint32_t m_graphics_queue_family = UINT32_MAX;
	uint32_t m_present_queue_family = UINT32_MAX;
	VmaAllocator m_allocator = nullptr;
	static VkFormat resolve_upload_format();
	static constexpr uint32_t k_max_frames_in_flight = 2;

	VkCommandPool m_graphics_command_pool = VK_NULL_HANDLE;
	std::array<VkCommandBuffer, k_max_frames_in_flight> m_graphics_command_buffers{};
	std::array<VkSemaphore, k_max_frames_in_flight> m_image_available_semaphores{};
	std::array<VkFence, k_max_frames_in_flight> m_in_flight_fences{};

	// --- Swapchain ---
	VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
	VkFormat m_swapchain_format = VK_FORMAT_UNDEFINED;
	VkExtent2D m_swapchain_extent = {0, 0};
	std::vector<VkImage> m_swapchain_images;
	std::vector<VkImageView> m_swapchain_image_views;
	std::vector<VkSemaphore> m_swapchain_render_finished_semaphores;
	std::vector<VkFence> m_swapchain_images_in_flight;

	// --- Per-frame staging (ring buffer for multi-threaded rendering) ---
	struct FrameSlot {
		VkBuffer staging_buffer = VK_NULL_HANDLE;
		VmaAllocation staging_allocation = nullptr;
		void* staging_mapped = nullptr;
		bool staging_mapped_by_vma_map = false;
		VkDeviceSize staging_size = 0;

		// Frame metadata snapshot (written by producer, read by consumer)
		int monid = 0;
		int texture_width = 0;
		int texture_height = 0;
		bool has_frame = false;

		// Overlay visibility snapshots
		bool draw_osd = false;
		bool draw_bezel = false;
		bool draw_cursor = false;
		bool draw_osj = false;
		int cursor_x = 0, cursor_y = 0, cursor_w = 0, cursor_h = 0;

		// CRT shader state snapshot
		bool crt_active = false;
		float crt_time = 0.0f;

		// On-screen joystick position snapshot
		int osj_screen_w = 0, osj_screen_h = 0;
		SDL_Rect osj_base_rect{}, osj_knob_rect{};
		SDL_Rect osj_btn1_rect{}, osj_btn2_rect{}, osj_btnkb_rect{};

		// Crop + scaling state snapshot
		SDL_Rect crop{};
		int crop_display_width = 0;
		int crop_display_height = 0;
		bool native_auto_crop = false;
		bool integer_scaling = false;
		bool auto_scaling = false;
		bool stretch_to_fill = false;
		bool linear_filter = false;
		bool picasso_on = false;
		bool screen_is_picasso = false;
		int scalepicasso = 0;
		int rtg_integer_scale_limit = 0;
		float desired_aspect = 4.0f / 3.0f;
		bool correct_native_aspect = false;
		bool exclusive_fullscreen = false;
		int desktop_width = 0;
		int desktop_height = 0;

		// Zero-copy RTG path
		bool zerocopy = false;
		const void* zerocopy_ptr = nullptr;
		size_t zerocopy_pitch = 0;

		// Slot state for producer-consumer coordination
		enum class State { FREE, READY };
		std::atomic<State> state{State::FREE};

		// Non-copyable/non-movable due to std::atomic member
		FrameSlot() = default;
		FrameSlot(const FrameSlot&) = delete;
		FrameSlot& operator=(const FrameSlot&) = delete;
		FrameSlot(FrameSlot&&) = delete;
		FrameSlot& operator=(FrameSlot&&) = delete;
	};

	// Staging-only state for alloc_texture rollback (no atomic, copyable)
	struct StagingState {
		VkBuffer buffer = VK_NULL_HANDLE;
		VmaAllocation allocation = nullptr;
		void* mapped = nullptr;
		bool mapped_by_vma_map = false;
		VkDeviceSize size = 0;
	};
	std::array<FrameSlot, k_max_frames_in_flight> m_frame_slots;
	uint32_t m_producer_index = 0;  // written by emu thread only
	uint32_t m_consumer_index = 0;  // written by render thread only

	// --- Render thread ---
	std::thread m_render_thread;
	std::mutex m_frame_mutex;
	std::condition_variable m_frame_ready_cv;
	std::condition_variable m_frame_consumed_cv;
	std::atomic<bool> m_render_thread_running{false};
	std::atomic<bool> m_render_thread_exit{false};
	std::atomic<bool> m_render_thread_paused{false};
	std::mutex m_pause_mutex;
	std::condition_variable m_pause_ack_cv;
	std::atomic<bool> m_pause_acknowledged{false};

	void start_render_thread();
	void stop_render_thread();
	void pause_render_thread();
	void resume_render_thread();
	static void render_thread_func(VulkanRenderer* self);
	bool record_and_submit(uint32_t slot_index);
	std::mutex m_overlay_mutex; // protects overlay texture upload/read
	bool allocate_frame_slot_staging(FrameSlot& slot, VkDeviceSize required_size);
	void cleanup_frame_slot_staging(FrameSlot& slot);

	VkImage m_upload_texture_image = VK_NULL_HANDLE;
	VmaAllocation m_upload_texture_allocation = nullptr;
	VkImageView m_upload_texture_view = VK_NULL_HANDLE;
	VkExtent2D m_upload_texture_extent = {0, 0};
	// Vulkan samplers are immutable, so both filters are created up front and the
	// matching descriptor set is bound per frame instead of recreating a sampler.
	VkSampler m_upload_texture_sampler = VK_NULL_HANDLE;
	VkSampler m_upload_texture_sampler_linear = VK_NULL_HANDLE;

	VkDescriptorSetLayout m_texture_descriptor_set_layout = VK_NULL_HANDLE;
	VkDescriptorPool m_texture_descriptor_pool = VK_NULL_HANDLE;
	VkDescriptorSet m_texture_descriptor_set = VK_NULL_HANDLE;
	VkDescriptorSet m_texture_descriptor_set_linear = VK_NULL_HANDLE;

	VkPipelineLayout m_graphics_pipeline_layout = VK_NULL_HANDLE;
	VkShaderModule m_vertex_shader_module = VK_NULL_HANDLE;
	VkShaderModule m_fragment_shader_module = VK_NULL_HANDLE;
	VkShaderModule m_crt_fragment_shader_module = VK_NULL_HANDLE;
	VkPipeline m_crt_pipeline = VK_NULL_HANDLE;
	bool m_crt_shader_active = false;
	std::string m_crt_shader_name;
	float m_crt_time = 0.0f;

	VkRenderPass m_render_pass = VK_NULL_HANDLE;
	std::vector<VkFramebuffer> m_swapchain_framebuffers;
	VkPipeline m_graphics_pipeline = VK_NULL_HANDLE;

	int m_upload_texture_width = 0;
	int m_upload_texture_height = 0;
	VkFormat m_upload_texture_cached_format = VK_FORMAT_UNDEFINED;

	bool m_logged_upload_reuse = false;
	bool m_logged_upload_recreate = false;
	bool m_has_uploaded_frame = false;
	bool m_logged_first_upload = false;
	bool m_logged_first_submit = false;
	bool m_logged_first_present = false;
	std::atomic<bool> m_swapchain_recreate_requested{false};
	std::atomic<bool> m_present_retry_needed{false};
	bool m_logged_zero_extent_skip = false;
	bool m_integer_scaling = false;
	bool m_linear_filter = false;
	bool m_stretch_to_fill = false;
	uint32_t m_current_frame = 0;

	// --- Generic overlay texture (reusable for bezel, cursor, vkbd, joystick) ---
	struct OverlayTexture {
		VkImage image = VK_NULL_HANDLE;
		VmaAllocation allocation = nullptr;
		VkImageView view = VK_NULL_HANDLE;
		VkSampler sampler = VK_NULL_HANDLE;
		VkBuffer staging_buffer = VK_NULL_HANDLE;
		VmaAllocation staging_allocation = nullptr;
		void* staging_mapped = nullptr;
		bool staging_mapped_by_vma_map = false;
		VkDeviceSize staging_size = 0;
		VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
		int width = 0;
		int height = 0;
		bool dirty = false;
	};

	bool upload_overlay_texture(OverlayTexture& tex, SDL_Surface* surface);
	void cleanup_overlay_texture(OverlayTexture& tex);
	void record_overlay_copy(VkCommandBuffer cmd, OverlayTexture& tex);
	void record_overlay_draw(VkCommandBuffer cmd, const OverlayTexture& tex,
		int x, int y, int w, int h, float alpha = 1.0f);

	// --- Bezel overlay ---
	OverlayTexture m_bezel_tex{};
	std::string m_loaded_bezel_name;
	int m_bezel_tex_w = 0;
	int m_bezel_tex_h = 0;
	float m_bezel_hole_x = 0, m_bezel_hole_y = 0, m_bezel_hole_w = 0, m_bezel_hole_h = 0;

	// --- Software cursor overlay ---
	OverlayTexture m_cursor_tex{};

	// --- VKBD overlay ---
	// --- On-screen joystick overlay ---
	OverlayTexture m_osj_base_tex{};
	OverlayTexture m_osj_knob_tex{};
	OverlayTexture m_osj_btn1_tex{};
	OverlayTexture m_osj_btn2_tex{};
	OverlayTexture m_osj_btnkb_tex{};

	// --- OSD overlay ---
	VkImage m_osd_image = VK_NULL_HANDLE;
	VmaAllocation m_osd_allocation = nullptr;
	VkImageView m_osd_image_view = VK_NULL_HANDLE;
	VkSampler m_osd_sampler = VK_NULL_HANDLE;
	VkBuffer m_osd_staging_buffer = VK_NULL_HANDLE;
	VmaAllocation m_osd_staging_allocation = nullptr;
	void* m_osd_staging_mapped = nullptr;
	bool m_osd_staging_mapped_by_vma_map = false;
	VkDeviceSize m_osd_staging_size = 0;
	VkDescriptorSet m_osd_descriptor_set = VK_NULL_HANDLE;
	VkPipeline m_osd_pipeline = VK_NULL_HANDLE;
	int m_osd_width = 0;
	int m_osd_height = 0;
	bool m_osd_uploaded = false;

	// --- ImGui ---
	VkDescriptorPool m_imgui_descriptor_pool = VK_NULL_HANDLE;
	bool m_imgui_pipeline_stale = false;
	uint32_t m_imgui_init_image_count = 0; // ImageCount used at ImGui_ImplVulkan_Init time

	// --- Debug ---
	VkDebugUtilsMessengerEXT m_debug_messenger = VK_NULL_HANDLE;

	// --- Associated window ---
	SDL_Window* m_window = nullptr;
	bool m_context_valid = false;

	// --- Private helpers ---
	bool create_instance();
	bool create_surface();
	bool pick_physical_device();
	bool create_logical_device();
	bool create_command_infrastructure();
	void cleanup_command_infrastructure();
	bool create_sync_objects();
	void cleanup_sync_objects();
	bool recreate_frame_sync_objects(uint32_t frame_index);
	bool create_swapchain_present_sync_objects();
	void cleanup_swapchain_present_sync_objects();
	bool create_swapchain(VkSwapchainKHR old_swapchain = VK_NULL_HANDLE);
	bool create_swapchain_image_views();
	void cleanup_swapchain();
	void cleanup_swapchain_image_views();
	void request_swapchain_recreate(const char* reason);
	bool recreate_swapchain();
	bool create_persistent_draw_resources();
	void cleanup_persistent_draw_resources();
	bool create_swapchain_draw_resources();
	void cleanup_swapchain_draw_resources();
	bool create_texture_sampler();
	void cleanup_texture_sampler();
	bool create_texture_descriptor_resources();
	void cleanup_texture_descriptor_resources();
	bool update_texture_descriptor_set();
	const char* get_selected_shader_name(int monid) const;
	void sync_crt_shader_selection(int monid);
	bool create_pipeline_layout();
	void cleanup_pipeline_layout();
	bool create_shader_modules();
	void cleanup_shader_modules();
	bool create_render_pass();
	void cleanup_render_pass();
	bool create_swapchain_framebuffers();
	void cleanup_swapchain_framebuffers();
	bool create_graphics_pipeline();
	void cleanup_graphics_pipeline();
	void cleanup_upload_resources();
	void cleanup_upload_staging();
	void cleanup_upload_texture();
	bool create_osd_pipeline();
	void cleanup_osd_pipeline();
	void cleanup_osd_resources();
	bool create_crt_shader_module();
	void cleanup_crt_shader_module();
	bool create_crt_pipeline();
	void cleanup_crt_pipeline();
	VkCommandBuffer begin_one_time_graphics_commands();
	bool end_one_time_graphics_commands(VkCommandBuffer command_buffer);
	void record_image_layout_transition(VkCommandBuffer command_buffer,
		VkImage image,
		VkImageLayout old_layout,
		VkImageLayout new_layout,
		VkAccessFlags src_access_mask,
		VkAccessFlags dst_access_mask,
		VkPipelineStageFlags src_stage_mask,
		VkPipelineStageFlags dst_stage_mask);
	bool transition_image_to_shader_read(VkImage image);
	bool transition_upload_texture_to_shader_read();
#ifndef NDEBUG
	bool setup_debug_messenger();
#endif

	// Device suitability checks
	bool is_device_suitable(VkPhysicalDevice device) const;
	bool check_device_extension_support(VkPhysicalDevice device) const;

	struct QueueFamilyIndices {
		uint32_t graphics = UINT32_MAX;
		uint32_t present = UINT32_MAX;
		bool is_complete() const { return graphics != UINT32_MAX && present != UINT32_MAX; }
	};
	QueueFamilyIndices find_queue_families(VkPhysicalDevice device) const;

	struct SwapchainSupportDetails {
		VkSurfaceCapabilitiesKHR capabilities{};
		std::vector<VkSurfaceFormatKHR> formats;
		std::vector<VkPresentModeKHR> present_modes;
	};
	SwapchainSupportDetails query_swapchain_support(VkPhysicalDevice device) const;

	// Swapchain configuration selection
	static VkSurfaceFormatKHR choose_surface_format(const std::vector<VkSurfaceFormatKHR>& formats);
	static VkPresentModeKHR choose_present_mode(const std::vector<VkPresentModeKHR>& modes);
	VkExtent2D choose_swap_extent(const VkSurfaceCapabilitiesKHR& capabilities) const;
};

// Helper to get the Vulkan renderer from the global g_renderer.
// Returns nullptr if g_renderer is null or not a VulkanRenderer.
VulkanRenderer* get_vulkan_renderer();

#endif // USE_VULKAN
