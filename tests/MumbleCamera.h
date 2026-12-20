#pragma once

#include "Nexus.h"
#include <dxgi.h>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

namespace vr {

// One read of the public Nexus DataLink resources. Only aggregate text survives.
// https://raidcore.gg/gw2/guides/tools/nexus/addon-development/shared-resources
// https://wiki.guildwars2.com/wiki/API%3AMumble
class MumbleCamera {
    std::string summary_ = "Nexus MumbleLink camera not sampled";

    // Windows ABI of Mumble::Data and Mumble::Identity (v1, not IdentityV2).
    // https://github.com/RaidcoreGG/gw2-mumble-cpp/blob/621a7949a44c00173ed9f95f8ade423432037c9d/Mumble.h
    // https://github.com/RaidcoreGG/Nexus/blob/v2026.12.8.1165/src/GW2/Mumble/MblReader.cpp#L39
    // Copy just the two direction vectors and one float, skipping every other
    // field in these shared records, including the JSON and all positions.
    struct Direction { float x, y, z; };
    static_assert(sizeof(Direction) == 12 && sizeof(wchar_t) == 2);
    static constexpr std::size_t frontOffset = 2 * sizeof(uint32_t)
        + 4 * sizeof(Direction) + 256 * sizeof(wchar_t);
    static constexpr std::size_t topOffset = frontOffset + sizeof(Direction);
    static constexpr std::size_t fovOffset = 48; // offsetof(Mumble::Identity, FOV)

    static double length(Direction v) {
        return std::hypot(double(v.x), double(v.y), double(v.z));
    }

public:
    void sample(AddonAPI_t* api, IDXGISwapChain* swap) {
        auto lookup = [api](const char* key) -> const std::byte* {
            return api && api->DataLink_Get
                ? static_cast<const std::byte*>(api->DataLink_Get(key)) : nullptr;
        };
        constexpr double pi = 3.141592653589793;
        constexpr double deg = 180.0 / pi;
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::fixed << std::setprecision(2) << "Nexus MumbleLink | ";
        Direction front{}, top{};
        const auto* pose = lookup(DL_MUMBLE_LINK);
        if (pose) {
            std::memcpy(&front, pose + frontOffset, sizeof(front));
            std::memcpy(&top, pose + topOffset, sizeof(top));
        }
        // A world-up hint need not be perpendicular to a pitched camera. A
        // well-conditioned cross product permits an orthonormal basis.
        const bool inferred = pose && length(top)<.001;
        if (inferred) top = {0,1,0};
        const auto nf = length(front), nt = length(top);
        const bool unit = std::abs(nf - 1) < 0.05 && std::abs(nt - 1) < 0.05;
        const double cross = unit ? length({top.y * front.z - top.z * front.y,
            top.z * front.x - top.x * front.z, top.x * front.y - top.y * front.x}) : 0;
        const bool valid = cross > 0.001;
        if (!pose) out << "basis unavailable";
        else if (!valid) out << "basis invalid";
        else if (inferred) out << "front valid, using synthetic world up";
        else out << (cross / (nf * nt) > 0.9999 ? "basis valid" : "basis valid after correcting up");

        float vertical = 0;
        if (const auto* identity = lookup(DL_MUMBLE_LINK_IDENTITY))
            std::memcpy(&vertical, identity + fovOffset, sizeof(vertical));
        DXGI_SWAP_CHAIN_DESC desc{};
        const bool sized = swap && SUCCEEDED(swap->GetDesc(&desc))
            && desc.BufferDesc.Width && desc.BufferDesc.Height;
        double focalPx = 0;
        if (vertical > 0.01 && vertical < pi - 0.01) {
            out << " | approx FOV " << vertical * deg << " deg V";
            if (sized) {
                focalPx = desc.BufferDesc.Height / (2 * std::tan(0.5 * vertical));
                out << ", " << 2 * std::atan(0.5 * desc.BufferDesc.Width / focalPx) * deg
                    << " deg H at " << desc.BufferDesc.Width << 'x' << desc.BufferDesc.Height;
            } else out << " | aspect unavailable";
        } else out << " | FOV unavailable";

        // Turn the horizontal heading around world up. Keep the observer at
        // the origin. Contrast with orbiting a point four metres in front.
        out << "\nSynthetic yaw (no camera control) | ";
        const double flat = std::hypot(double(front.x), double(front.z));
        if (valid && flat > 0.001) {
            const double x = front.x / flat, z = front.z / flat;
            const double yaw = pi / 2;
            const double rx = x * std::cos(yaw) + z * std::sin(yaw);
            const double rz = z * std::cos(yaw) - x * std::sin(yaw);
            const double change = std::atan2(z * rx - x * rz, x * rx + z * rz);
            out << "heading change " << change * deg
                << " deg | observer fixed (0 m) | 4 m orbit would move "
                << 4 * std::hypot(x - rx, z - rz) << " m";
        } else out << "heading unavailable";

        // Hypothetical parallel eyes. Pixel disparity is in source-image
        // units, conditional on a full-frame rectilinear viewport.
        out << "\nSynthetic stereo (64 mm IPD, no depth sample)";
        for (double z : {2.0, 8.0}) {
            out << " | " << int(z) << " m: " << 2 * std::atan(0.032 / z) * deg << " deg";
            if (focalPx) out << " (" << focalPx * 0.064 / z << " px)";
        }
        summary_ = out.str();
    }

    std::string report() const { return summary_; }
};

} // namespace vr
