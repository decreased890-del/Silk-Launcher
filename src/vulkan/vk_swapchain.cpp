#include "vk_swapchain.hpp"

#ifdef __ANDROID__
#include <android/native_window.h>
#else
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace falcon::vulkan {

namespace {

Backbuffer g_backbuffer;

struct Swapchain {
    VkSwapchainKHR handle = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    std::vector<VkImage> images;
    std::vector<VkSemaphore> renderDone;  // one per image: signalled by the frame's submission, waited for by the present
    bool vsync = true;
    std::atomic<bool> dirty = true;  // (also set by the presenting thread)
};
Swapchain g_swap;

void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::string("Vulkan: ") + what + " failed (" + api::resultName(result) + ")");
}

void framebufferSize(std::uint32_t& w, std::uint32_t& h) {
    int fw = 0, fh = 0;
#ifdef __ANDROID__
    if (core().window != nullptr) {
        auto* nw = reinterpret_cast<ANativeWindow*>(core().window);
        fw = ANativeWindow_getWidth(nw);
        fh = ANativeWindow_getHeight(nw);
    }
#else
    if (core().window != nullptr) glfwGetFramebufferSize(core().window, &fw, &fh);
#endif
    w = fw > 0 ? static_cast<std::uint32_t>(fw) : 0;
    h = fh > 0 ? static_cast<std::uint32_t>(fh) : 0;
}

VkImageView makeView(VkImage image, VkFormat format, VkImageAspectFlags aspect) {
    VkImageViewCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = format;
    info.subresourceRange = {aspect, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    check(api::vkCreateImageView(core().device, &info, nullptr, &view), "vkCreateImageView");
    return view;
}

void releaseBackbufferImages(Backbuffer& bb) {
    // The GPU may still be reading them: they go when the frame in progress is done.
    if (bb.color.image == VK_NULL_HANDLE && bb.depth.image == VK_NULL_HANDLE) return;
    invalidateFramebuffers();
    Backbuffer old = bb;
    defer([old]() mutable {
        Core& c = core();
        if (old.colorView != VK_NULL_HANDLE) api::vkDestroyImageView(c.device, old.colorView, nullptr);
        if (old.depthView != VK_NULL_HANDLE) api::vkDestroyImageView(c.device, old.depthView, nullptr);
        destroyImage(old.color);
        destroyImage(old.depth);
    });
    bb.color = DeviceImage{};
    bb.depth = DeviceImage{};
    bb.colorView = VK_NULL_HANDLE;
    bb.depthView = VK_NULL_HANDLE;
}

void destroySwapchainObjects(bool destroyHandle) {
    Core& c = core();
    for (VkSemaphore s : g_swap.renderDone) api::vkDestroySemaphore(c.device, s, nullptr);
    g_swap.renderDone.clear();
    g_swap.images.clear();
    if (destroyHandle && g_swap.handle != VK_NULL_HANDLE) {
        api::vkDestroySwapchainKHR(c.device, g_swap.handle, nullptr);
        g_swap.handle = VK_NULL_HANDLE;
    }
}

// Makes (or remakes) the swapchain to fit the window. False when it cannot be made now (the window is minimised).
bool ensureSwapchain() {
    Core& c = core();
    std::uint32_t fw = 0, fh = 0;
    framebufferSize(fw, fh);
    if (fw == 0 || fh == 0) return false;
    if (g_swap.handle != VK_NULL_HANDLE && !g_swap.dirty && g_swap.extent.width == fw && g_swap.extent.height == fh) return true;

    waitPresented(nullptr);
    api::vkDeviceWaitIdle(c.device);
    VkSurfaceCapabilitiesKHR caps{};
    check(api::vkGetPhysicalDeviceSurfaceCapabilitiesKHR(c.physical, c.surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    if ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) throw std::runtime_error("Vulkan: the swapchain cannot be copied onto");

    std::uint32_t count = 0;
    api::vkGetPhysicalDeviceSurfaceFormatsKHR(c.physical, c.surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    api::vkGetPhysicalDeviceSurfaceFormatsKHR(c.physical, c.surface, &count, formats.data());
    VkSurfaceFormatKHR chosen = formats.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : formats[0];
    for (const VkSurfaceFormatKHR& f : formats) {  // a plain UNORM format: the values of the picture go to the screen as they are
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            if (f.format == VK_FORMAT_B8G8R8A8_UNORM) break;
        }
    }
    count = 0;
    api::vkGetPhysicalDeviceSurfacePresentModesKHR(c.physical, c.surface, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    api::vkGetPhysicalDeviceSurfacePresentModesKHR(c.physical, c.surface, &count, modes.data());
    const auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;  // (always there: waits for the display)
    if (!g_swap.vsync) mode = has(VK_PRESENT_MODE_IMMEDIATE_KHR) ? VK_PRESENT_MODE_IMMEDIATE_KHR : (has(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR);

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu) {
        extent.width = std::clamp(fw, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(fh, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0) return false;
    std::uint32_t imageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount != 0) imageCount = std::min(imageCount, caps.maxImageCount);
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if ((caps.supportedCompositeAlpha & alpha) == 0) {
        for (const VkCompositeAlphaFlagBitsKHR candidate : {VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR}) {
            if ((caps.supportedCompositeAlpha & candidate) != 0) {
                alpha = candidate;
                break;
            }
        }
    }

    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = c.surface;
    info.minImageCount = imageCount;
    info.imageFormat = chosen.format;
    info.imageColorSpace = chosen.colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
#ifdef __ANDROID__
    // On Android landscape displays whose hardware panel is portrait, caps.currentTransform is ROTATE_90/270;
    // requesting IDENTITY lets SurfaceFlinger rotate in the hardware composer so the rendered image stays upright.
    info.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) != 0
                            ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                            : caps.currentTransform;
#else
    info.preTransform = caps.currentTransform;
#endif
    info.compositeAlpha = alpha;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = g_swap.handle;
    VkSwapchainKHR made = VK_NULL_HANDLE;
    const VkResult result = api::vkCreateSwapchainKHR(c.device, &info, nullptr, &made);
    destroySwapchainObjects(false);
    if (g_swap.handle != VK_NULL_HANDLE) api::vkDestroySwapchainKHR(c.device, g_swap.handle, nullptr);
    g_swap.handle = VK_NULL_HANDLE;
    check(result, "vkCreateSwapchainKHR");
    g_swap.handle = made;
    g_swap.format = chosen.format;
    g_swap.extent = extent;
    g_swap.dirty = false;
    count = 0;
    api::vkGetSwapchainImagesKHR(c.device, made, &count, nullptr);
    g_swap.images.resize(count);
    api::vkGetSwapchainImagesKHR(c.device, made, &count, g_swap.images.data());
    VkSemaphoreCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (std::uint32_t i = 0; i < count; ++i) {
        VkSemaphore s = VK_NULL_HANDLE;
        check(api::vkCreateSemaphore(c.device, &si, nullptr, &s), "vkCreateSemaphore");
        g_swap.renderDone.push_back(s);
    }
    return true;
}

}  // namespace

Backbuffer& backbuffer() { return g_backbuffer; }

void transitionImage(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to, std::uint32_t levels, std::uint32_t layers) {
    if (core().hasSync2 && api::vkCmdPipelineBarrier2 != nullptr) {
        VkImageMemoryBarrier2 b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = {aspect, 0, levels, 0, layers};
        VkDependencyInfo dep{};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b;
        api::vkCmdPipelineBarrier2(cmd, &dep);
    } else {
        auto compatLayout = [&](VkImageLayout l) {
            if (l == VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL) {
                return (aspect & VK_IMAGE_ASPECT_COLOR_BIT) != 0 ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            }
            return l;
        };
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b.oldLayout = compatLayout(from);
        b.newLayout = compatLayout(to);
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = {aspect, 0, levels, 0, layers};
        api::vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
}

void fullBarrier(VkCommandBuffer cmd) {
    if (core().hasSync2 && api::vkCmdPipelineBarrier2 != nullptr) {
        VkMemoryBarrier2 m{};
        m.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        m.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        m.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        m.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        m.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo dep{};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep.memoryBarrierCount = 1;
        dep.pMemoryBarriers = &m;
        api::vkCmdPipelineBarrier2(cmd, &dep);
    } else {
        VkMemoryBarrier m{};
        m.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        m.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        m.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        api::vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &m, 0, nullptr, 0, nullptr);
    }
}

void ensureBackbuffer() {
    Core& c = core();
    Backbuffer& bb = g_backbuffer;
    std::uint32_t w = 0, h = 0;
    framebufferSize(w, h);
    if (w == 0 || h == 0) {  // (a minimised window: the picture keeps its size)
        if (bb.color.image != VK_NULL_HANDLE) return;
        w = std::max<std::uint32_t>(w, 1);
        h = std::max<std::uint32_t>(h, 1);
    }
    if (bb.color.image != VK_NULL_HANDLE && bb.width == w && bb.height == h) return;
    releaseBackbufferImages(bb);
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8G8B8A8_UNORM;
    info.extent = {w, h, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!createImage(info, bb.color)) throw std::runtime_error("Vulkan: no memory for the window's picture");
    info.format = c.depthFormat;
    info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (!createImage(info, bb.depth)) throw std::runtime_error("Vulkan: no memory for the window's depth buffer");
    bb.colorView = makeView(bb.color.image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
    bb.depthView = makeView(bb.depth.image, c.depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT);
    bb.width = w;
    bb.height = h;
    bb.colorLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    bb.depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    bb.colorValid = false;
    bb.depthValid = false;
}

void destroyBackbuffer() {
    Core& c = core();
    Backbuffer& bb = g_backbuffer;
    if (c.device != VK_NULL_HANDLE) {
        if (bb.colorView != VK_NULL_HANDLE) api::vkDestroyImageView(c.device, bb.colorView, nullptr);
        if (bb.depthView != VK_NULL_HANDLE) api::vkDestroyImageView(c.device, bb.depthView, nullptr);
        destroyImage(bb.color);
        destroyImage(bb.depth);
    }
    bb = Backbuffer{};
}

namespace {

// One frame to put on the window: the copy onto a swapchain image, the submission of the frame and the present.
struct PresentJob {
    Frame* frame = nullptr;
    VkImage picture = VK_NULL_HANDLE;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

void showFrame(const PresentJob& job) {
    Core& c = core();
    Frame& f = *job.frame;
    std::uint32_t index = 0;
    const VkResult got = api::vkAcquireNextImageKHR(c.device, g_swap.handle, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &index);
    if (got == VK_ERROR_OUT_OF_DATE_KHR) {  // (this frame is not shown; the next one makes a new swapchain)
        g_swap.dirty = true;
        queueFrame(f, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE);
        return;
    }
    if (got == VK_SUBOPTIMAL_KHR) g_swap.dirty = true;
    else check(got, "vkAcquireNextImageKHR");

    check(api::vkResetCommandPool(c.device, f.presentPool, 0), "vkResetCommandPool");
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(api::vkBeginCommandBuffer(f.presentCmd, &bi), "vkBeginCommandBuffer");
    const VkImage target = g_swap.images[index];
    transitionImage(f.presentCmd, target, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {0, 0, 0};
    blit.srcOffsets[1] = {static_cast<std::int32_t>(job.width), static_cast<std::int32_t>(job.height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    // The picture's first row is its bottom: the copy turns it over.
    blit.dstOffsets[0] = {0, static_cast<std::int32_t>(g_swap.extent.height), 0};
    blit.dstOffsets[1] = {static_cast<std::int32_t>(g_swap.extent.width), 0, 1};
    const bool sameSize = job.width == g_swap.extent.width && job.height == g_swap.extent.height;
    api::vkCmdBlitImage(f.presentCmd, job.picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, sameSize ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    transitionImage(f.presentCmd, target, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    check(api::vkEndCommandBuffer(f.presentCmd), "vkEndCommandBuffer");

    queueFrame(f, f.presentCmd, f.acquired, g_swap.renderDone[index]);
    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &g_swap.renderDone[index];
    pi.swapchainCount = 1;
    pi.pSwapchains = &g_swap.handle;
    pi.pImageIndices = &index;
    const VkResult r = api::vkQueuePresentKHR(c.queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) g_swap.dirty = true;
    else if (r != VK_SUCCESS) check(r, "vkQueuePresentKHR");
}

// Presenting costs the driver a good part of a millisecond; OpenGL drivers do it on a thread of their own, and so does this. FALCON_VK_NO_PRESENT_THREAD=1 keeps it on
// the frame's thread.
struct Presenter {
    std::thread thread;
    std::mutex mutex;
    std::condition_variable work, done;
    std::deque<PresentJob> jobs;
    const Frame* running = nullptr;
    bool quit = false;
    std::exception_ptr error;

    ~Presenter() { stop(); }

    void run() {
        std::unique_lock lock(mutex);
        for (;;) {
            work.wait(lock, [this] { return quit || !jobs.empty(); });
            if (jobs.empty()) return;
            const PresentJob job = jobs.front();
            jobs.pop_front();
            running = job.frame;
            lock.unlock();
            std::exception_ptr failed;
            try {
                showFrame(job);
            } catch (...) {
                failed = std::current_exception();
            }
            lock.lock();
            if (failed) {
                error = failed;
                jobs.clear();
            }
            running = nullptr;
            done.notify_all();
        }
    }

    void push(const PresentJob& job) {
        static const bool direct = std::getenv("FALCON_VK_NO_PRESENT_THREAD") != nullptr;
        if (direct) {
            showFrame(job);
            return;
        }
        std::lock_guard lock(mutex);
        if (!thread.joinable()) thread = std::thread([this] { run(); });
        jobs.push_back(job);
        work.notify_one();
    }

    void wait(const Frame* f) {
        std::unique_lock lock(mutex);
        const auto pending = [this, f] {
            if (f == nullptr) return running != nullptr || !jobs.empty();
            return running == f || std::any_of(jobs.begin(), jobs.end(), [f](const PresentJob& j) { return j.frame == f; });
        };
        while (pending()) {
            done.wait_for(lock, std::chrono::milliseconds(1));
#ifdef _WIN32
            // A present may send a message to the window and wait for its thread to answer (a change of full screen does): answer it while waiting here.
            MSG message;
            PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
#endif
        }
        if (error) std::rethrow_exception(std::exchange(error, nullptr));
    }

    void stop() {
        {
            std::lock_guard lock(mutex);
            quit = true;
            work.notify_all();
        }
        if (thread.joinable()) thread.join();
        quit = false;
    }
};
Presenter g_presenter;  // (after g_swap: its thread is joined before the swapchain's data goes)

}  // namespace

void waitPresented(const Frame* f) { g_presenter.wait(f); }

void presentBackbuffer() {
    Core& c = core();
    if (!c.frameBegun) return;  // (nothing was drawn this frame)
    Backbuffer& bb = g_backbuffer;
    Frame& f = frame();
    if (!c.presentable || c.surface == VK_NULL_HANDLE || bb.color.image == VK_NULL_HANDLE || !ensureSwapchain()) {
        submitFrame();
        advanceFrame();
        return;
    }
    transitionImage(f.cmd, bb.color.image, VK_IMAGE_ASPECT_COLOR_BIT, bb.colorLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    bb.colorLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    closeFrame();
    g_presenter.push({&f, bb.color.image, bb.width, bb.height});
    advanceFrame();
}

void setSwapchainVsync(bool vsync) {
    if (g_swap.vsync == vsync) return;
    g_swap.vsync = vsync;
    g_swap.dirty = true;
}

void markSwapchainDirty() { g_swap.dirty = true; }

void destroySwapchain() {
    Core& c = core();
    if (c.device == VK_NULL_HANDLE) return;
    waitPresented(nullptr);
    g_presenter.stop();
    api::vkDeviceWaitIdle(c.device);
    destroySwapchainObjects(true);
    g_swap.dirty = true;
}

}  // namespace falcon::vulkan
