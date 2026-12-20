#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

// An image file decoded into RGBA pixels, four bytes per pixel.
struct DecodedImage
{
    std::string name;
    // Matches the id given to request(), so the renderer can tell a current
    // result from one whose texture was unloaded or reloaded meanwhile.
    uint64_t requestId = 0;
    std::vector<unsigned char> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    // Empty on success, otherwise why decoding failed.
    std::string error;
};

// Decodes image files on a background thread, so reading and decompressing
// a large PNG or JPEG never blocks the frame. It does no Vulkan work: the
// renderer turns finished results into GPU textures on the main thread.
//
//   main thread                     loader thread
//   request(name, path, id)  --->   decode the file with stb_image
//   takeFinished()          <---    push the DecodedImage
class TextureLoader
{
public:
    TextureLoader();
    // Stops the thread. A decode in progress finishes first; queued
    // requests are dropped.
    ~TextureLoader() = default;

    TextureLoader(const TextureLoader &) = delete;
    TextureLoader &operator=(const TextureLoader &) = delete;

    void request(std::string name, std::filesystem::path path, uint64_t requestId);
    // Drops queued requests for this name that have not started yet, so the
    // thread does not spend time on a texture nobody wants any more. A
    // decode already running still finishes; the renderer ignores it.
    void cancel(const std::string &name);
    // Returns every result finished since the last call. Never waits.
    std::vector<DecodedImage> takeFinished();

    // Decodes one file on the calling thread. Used for preloading, where
    // waiting is fine, and by the loader thread itself.
    static DecodedImage decode(std::string name, const std::filesystem::path &path, uint64_t requestId);

private:
    struct Request
    {
        std::string name;
        std::filesystem::path path;
        uint64_t requestId = 0;
    };

    void run(std::stop_token stop);

    // The mutex guards both lists. Each side holds it only to push or take
    // items, never while decoding.
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Request> requests_;
    std::vector<DecodedImage> finished_;
    // Declared last: it starts after the members it uses exist, and on
    // destruction it is stopped and joined before they are destroyed.
    std::jthread thread_;
};
