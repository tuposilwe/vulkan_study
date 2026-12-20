// TextureLoader decodes image files on a worker thread.
// docs/renderer-guide.md section 6, "Loading and unloading during play",
// shows where it fits in the texture lifecycle.
#include "renderer/TextureLoader.hpp"

#include "stb_image.h"

#include <cstring>
#include <utility>

TextureLoader::TextureLoader()
    : thread_([this](std::stop_token stop) { run(stop); })
{
}

void TextureLoader::request(std::string name, std::filesystem::path path, uint64_t requestId)
{
    {
        std::lock_guard lock(mutex_);
        requests_.push_back(Request{std::move(name), std::move(path), requestId});
    }
    wake_.notify_one();
}

void TextureLoader::cancel(const std::string &name)
{
    std::lock_guard lock(mutex_);
    std::erase_if(requests_, [&](const Request &request) { return request.name == name; });
}

std::vector<DecodedImage> TextureLoader::takeFinished()
{
    std::lock_guard lock(mutex_);
    return std::exchange(finished_, {});
}

DecodedImage TextureLoader::decode(std::string name, const std::filesystem::path &path, uint64_t requestId)
{
    DecodedImage image{std::move(name), requestId};
    int width = 0;
    int height = 0;
    int channels = 0;
    // STBI_rgb_alpha forces four channels even for images without alpha, so
    // every texture has the same RGBA8 layout on the GPU. stb_image keeps no
    // shared state for this, so two threads may decode at the same time.
    stbi_uc *pixels = stbi_load(path.string().c_str(), &width, &height, &channels, STBI_rgb_alpha);
    if (!pixels)
    {
        image.error = "Failed to load texture: " + path.string() + " (" + stbi_failure_reason() + ")";
        return image;
    }
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels.resize(static_cast<size_t>(width) * height * 4);
    std::memcpy(image.pixels.data(), pixels, image.pixels.size());
    stbi_image_free(pixels);
    return image;
}

void TextureLoader::run(std::stop_token stop)
{
    while (true)
    {
        Request next;
        {
            // Sleep until there is work or the loader is being destroyed.
            // Passing the stop token makes the wait end on a stop request.
            std::unique_lock lock(mutex_);
            if (!wake_.wait(lock, stop, [this] { return !requests_.empty(); }))
                return;
            next = std::move(requests_.front());
            requests_.pop_front();
        }

        // The slow part runs without the lock, so the main thread can keep
        // adding requests and taking results meanwhile.
        DecodedImage image = decode(std::move(next.name), next.path, next.requestId);

        std::lock_guard lock(mutex_);
        finished_.push_back(std::move(image));
    }
}
