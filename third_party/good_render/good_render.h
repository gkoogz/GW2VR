#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cwchar>

// GW2 Good Render calls your addon at moments inside the game's frame. You draw into the frame, not over it. Your
// drawing can go under the game's windows, or into the world.
//
// **Use this header unchanged**, from https://github.com/HasKha/gw2-good-render. The service still calls an addon
// built against an older header, but that header is deprecated. Update to the latest.
//
// The service keeps your callback in a table in shared memory. The table is a named file mapping that every addon
// opens. The service calls your callback from the game's render thread, with no lock. It counts each call, so
// unsubscribe() can wait for one in progress.

struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;
struct ImDrawList;
// Nexus's MumbleLink, from its Mumble.h.
namespace Mumble {
struct Data;
}

namespace good_render {

// In frame order.
enum MomentId : uint32_t {
    // Opaque geometry (terrain, gadgets, characters) is done. The game's ground telegraphs are next.
    MOMENT_AFTER_OPAQUE = 0,
    // The game's ground telegraphs are done. Water, particles and effects are next. They blend over what you draw here.
    MOMENT_AFTER_DECALS = 1,
    // The surface pass is done. What is drawn here still goes through post-processing.
    MOMENT_SURFACE_END = 2,
    // The world is finished. The game's UI is next.
    MOMENT_WORLD_FINISHED = 3,
    // Inside the game's UI. Over its names, nameplates, damage numbers and HUD. Under its NPC dialog, windows and
    // tooltips.
    MOMENT_BEFORE_WINDOWS = 4,
    // The game's UI is done. Addon overlays are next.
    MOMENT_UI_FINISHED = 5,
};

// The camera the game draws this frame with. Its space is MumbleLink's: metres, x right, y up, z forward,
// left-handed.
//
// The matrices are column-major, element [column * 4 + row]. So clip = matrix * (x, y, z, 1). Pass them unchanged to
// glm::make_mat4() or DirectXMath's XMLoadFloat4x4(). DirectXMath's row vectors (v * M) give the same result from the
// same memory.
struct Camera {
    float position[3];
    float front[3];  // unit length
    float up[3];     // unit length, square to front
    float fov;       // vertical, radians
    // The scene's width over its height, as the projection uses it. It differs from the window's when the game
    // renders below the monitor's resolution.
    float aspect;
    // World to view, lookAtLH. View z is the view depth, in metres.
    float view[16];
    // View to clip, perspectiveLH with D3D's 0..1 depth, from 0.1 m to 10 km. Clip w is the view depth.
    // The game's planes differ. To compare with the game's depth, compare clip w with linear_depth * z_far.
    float projection[16];
    float view_projection[16];
};

// What hides your world quad: world_quad's last argument. Any other value is HIDDEN_BEHIND_SCENE.
enum HiddenBehind : uint32_t {
    // Nothing hides it. It draws over everything, like draw_list without push_depth, but foreshortens like the world.
    HIDDEN_BEHIND_NOTHING = 0,
    // Only characters: players, NPCs and the rest. It shows through walls and hills, but never through someone
    // standing in front of it.
    HIDDEN_BEHIND_CHARACTERS = 1,
    // Everything solid the game drew: terrain, props and characters.
    HIDDEN_BEHIND_SCENE = 2,
};

// Map::transition: whether the full map is opening, open or closing.
enum MapTransition : uint32_t {
    MAP_OPENING = 0,
    // The opening has finished. The game stops drawing the world while the map covers it, so no moment comes. Until
    // the closing begins, draw over the map from Nexus, using MumbleLink's Context.Compass.
    MAP_OPEN = 1,
    MAP_CLOSING = 2,
};

// The full map as the game draws it this frame, also while it opens and closes. MumbleLink's Context.Compass lacks
// this. The service reads it at Present, like the camera.
struct Map {
    uint32_t transition;  // MapTransition
    // 0 closed to 1 open. It rises linearly over the 0.6 s the opening takes. Closing runs it back from 1, once the
    // map has moved back to where it opened.
    float progress;
    // The map's view. These are the same numbers as MumbleLink's Context.Compass.Center and Scale, read from the
    // game's memory. Use them as you would MumbleLink's, to put a point of the continent on the window.
    float centre[2];
    float scale;
    // How much the game magnifies the map, about the window's centre c. A point that centre and scale put at window
    // pixel p shows at c + zoom * (p - c). 20 as the opening begins, 1 once open.
    float zoom;
    // The map's opacity, 0 to 1. Draw on the map at this opacity, so your drawing fades in and out with it.
    float fade;
};

// What a moment hands you. Valid only during your callback.
struct Moment {
    uint32_t moment;  // MomentId
    // The size of the bound target, in its pixels.
    // - Up to WORLD_FINISHED: the scene's. It is smaller than the window with resolution scaling.
    // - After: the window's.
    uint32_t width;
    uint32_t height;
    // linear_depth's far plane, in metres. View depth is linear_depth * z_far.
    float z_far;
    // Null until the game first writes MumbleLink.
    const Camera* camera;
    // How many of the bound target's pixels make one window pixel: 1 in the game's UI.
    float pixels_per_window_pixel;

    // The game's immediate context, with the game's targets and state bound.
    // IF YOU CHANGE ANYTHING IN IT, RESTORE IT TO WHAT IT WAS BEFORE RETURNING.
    // The game relies on this state to render. Any change you leave behind breaks its rendering.
    // Never write a target's alpha. In the world, the engine uses it as a per-pixel tag.
    ID3D11DeviceContext* context;

    // The scene's prepass colour. Its alpha * 255 is:
    // - 0 on most of the world.
    // - 1 where the game puts no decals.
    // - 3 on foliage.
    // - 5 on characters.
    // The service copies it at AFTER_OPAQUE, because the game's does not last to the end of the world. So it holds the
    // same at every moment. In the game's UI, its size differs from the bound target's. Sample it there by screen
    // fraction, not by pixel. Only read it. Never bind it as a target.
    ID3D11ShaderResourceView* mask;

    // An R32_FLOAT of opaque geometry's view depth divided by z_far. The sky reads 1. Sized like mask.
    ID3D11ShaderResourceView* linear_depth;

    // An empty ImGui list to draw into, like Nexus's background list. The service draws it into the game's frame after
    // your callback returns.
    // - In window pixels, with the font atlas bound and a full-screen clip rectangle.
    // - It uses Nexus's ImGui 1.80, which every Nexus addon shares.
    // - Each command's TextureId is an ID3D11ShaderResourceView*.
    // - Clip rectangles work as in ImGui: PushClipRect() and PopClipRect().
    // - The service ignores your user callbacks.
    // - Nothing hides it, unless you push_depth.
    // - The service samples textures linear and wrapping, as Nexus does. A uv past 0..1 repeats the texture.
    ImDrawList* draw_list;

    // Like ImGui's AddImageQuad(), but at points in the world, in MumbleLink metres.
    // - Its texture foreshortens with distance. On draw_list it would not.
    // - `hidden_behind` picks what hides it.
    // - The service draws quads after your callback returns, before draw_list, in the order you call this.
    //
    // - `texture` is an ID3D11ShaderResourceView*, as AddImageQuad() takes, or null for a plain colour.
    // - `colour` is an IM_COL32.
    // - The corners go round the quad in either direction, with uvs[i] at corners[i]. Null uvs map the whole texture:
    //   (0,0) (1,0) (1,1) (0,1).
    // - The service drops a quad with a corner that is not finite.
    //
    // The service samples the texture wrapping, with mipmaps and anisotropic filtering. uvs past 0..1 repeat it.
    // - For a texture of one mip level, the service makes a mipmapped copy the first time it draws it. Later changes
    //   to the texture do not show.
    // - The service draws a dynamic texture, a render target or a shared texture directly. Use one of these for a
    //   texture you change.
    // - From far off, a sprite sheet's images blend into their neighbours, as in any mipmapped texture.
    //
    // Keep the texture alive until unsubscribe() returns.
    //
    // Null outside the world (BEFORE_WINDOWS on) and without a camera. Use draw_list then.
    void (*world_quad)(const float corners[4][3], const float uvs[4][2], void* texture, uint32_t colour, HiddenBehind hidden_behind);
    // A world_quad facing the camera, like an icon. It spans `half_width` and `half_height` metres each way from
    // `centre`, and shows the whole texture. Null when world_quad is.
    void (*world_billboard)(const float centre[3], float half_width, float half_height, void* texture, uint32_t colour,
                            HiddenBehind hidden_behind);

    // The full map while the game draws it over the world, opening or closing. Null when no map is up, or when the
    // service could not read it.
    const Map* map;

    // linear_depth as a target, to draw into. Null at every moment but WORLD_FINISHED, and there when the service could
    // not make it.
    // Write a depth nearer than the scene's to hide the game's names, nameplates, health bars and target marker behind
    // it, as terrain does. It also hides the HIDDEN_BEHIND_SCENE quads of every subscriber called after you.
    // - Write values like linear_depth's: view depth over z_far.
    // - Write through a blend with D3D11_BLEND_OP_MIN, so nothing another addon hid shows again.
    // - Binding it unbinds linear_depth from every stage. D3D never lets a texture be read and written at once. Bind
    //   back what was bound before you return.
    ID3D11RenderTargetView* linear_depth_target;

    // MumbleLink for this frame: a copy of all 5460 bytes, which Nexus's Mumble::Data reads. `camera` and `map` come
    // from the same copy. The live MumbleLink may already hold the next frame. Read from here to place things by
    // MumbleLink, such as at the player's position. Null until the game first writes MumbleLink.
    const Mumble::Data* mumble_link;

    // Places what you add to draw_list from here on at `point`'s distance from the camera, in MumbleLink metres. Each
    // of its pixels is hidden where `hidden_behind` names something in front of it, as for world_quad. A post in front
    // of half a word hides that half. pop_depth() goes back to the depth pushed before.
    // - Pushes nest, as ImGui's PushClipRect() does.
    // - The service drops whatever you leave pushed when your callback returns.
    // - It works at every moment, the game's UI included. Without a camera, nothing hides the list.
    // - A point behind the camera counts as just in front of it.
    void (*push_depth)(const float point[3], HiddenBehind hidden_behind);
    void (*pop_depth)();
};

using Callback = void (*)(const Moment* moment);

// The version of Moment in this header. It rises whenever Moment changes. The service hands you the Moment of the
// version you built against, down to oldest_served. Every version but newest_served is deprecated. The service may
// stop serving it at any time.
//
// 2: Added `hidden_behind` parameter to `world_quad` and `world_billboard`.
// 3: Added `map`.
// 4: Added `linear_depth_target`, `mumble_link`, `push_depth` and `pop_depth`. draw_list honours clip rectangles.
//    Older versions' lists still clip nothing.
constexpr uint32_t MOMENT_VERSION = 4;

// More slots than there will be addons.
constexpr int MOST_SUBSCRIBERS = 64;

// Never write a slot. subscribe() and unsubscribe() do.
struct Slot {
    // subscribe() sets it first. unsubscribe() clears it last.
    std::atomic<uint32_t> claimed;
    // Callbacks run in ascending order, ties in slot order. The highest draws over the others.
    std::atomic<int32_t> order;
    // The MOMENT_VERSION you built against. The service calls only the versions it serves.
    std::atomic<uint32_t> version;
    std::atomic<Callback> callback;
    // Calls in progress. The service counts them around your callback and around what it draws for you. So
    // unsubscribe() returns only once nothing of yours is in use.
    std::atomic<uint32_t> calls;
};

// Use the block only through subscribe(), unsubscribe() and served(). Never write it directly.
struct Block {
    // The range of Moment versions the service calls. Only the service writes them. Both are zero while no service is
    // loaded, or while it cannot follow the frame.
    std::atomic<uint32_t> newest_served;
    std::atomic<uint32_t> oldest_served;
    Slot slots[MOST_SUBSCRIBERS];
};

static_assert(std::atomic<uint32_t>::is_always_lock_free && std::atomic<int32_t>::is_always_lock_free &&
                  std::atomic<Callback>::is_always_lock_free,
              "the block is shared between modules, so every atomic in it must be a plain word");

// ---- The block

struct Link {
    HANDLE mapping = nullptr;
    Block* block = nullptr;
};

// Opens this process's block. If you are first, it creates the block zeroed, with no subscribers and no service. The
// Link is empty only if Windows could not create the mapping. Treat that as no service.
inline Link open() {
    wchar_t name[64]{};
    // v1 is the block's layout, not Moment's version.
    swprintf_s(name, L"GW2GoodRender.v1.%lu", GetCurrentProcessId());
    Link link;
    link.mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Block), name);
    if (link.mapping != nullptr) {
        link.block = (Block*)MapViewOfFile(link.mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Block));
        if (link.block == nullptr) {
            CloseHandle(link.mapping);
            link.mapping = nullptr;
        }
    }
    return link;
}

// Closes your link. The block lives on while any addon has it open.
inline void close(Link& link) {
    if (link.block != nullptr) {
        UnmapViewOfFile(link.block);
    }
    if (link.mapping != nullptr) {
        CloseHandle(link.mapping);
    }
    link = Link{};
}

// ---- Subscribing

// Takes a free slot. The service calls `callback` at every moment from now on. Returns null when every slot is taken.
inline Slot* subscribe(Block& block, Callback callback, int32_t order) {
    for (Slot& slot : block.slots) {
        uint32_t free = 0;
        if (slot.claimed.compare_exchange_strong(free, 1)) {
            slot.order.store(order);
            slot.version.store(MOMENT_VERSION);
            // Last. The slot goes live once its callback is set.
            slot.callback.store(callback);
            return &slot;
        }
    }
    return nullptr;
}

// Stops calls to your callback, then waits up to a second for one in progress to return. After that, the service
// never calls your callback again, and you may unload. Never call it from inside your callback. It would wait for
// itself.
inline void unsubscribe(Slot& slot) {
    slot.callback.store(nullptr);
    for (int waited_ms = 0; waited_ms < 1000 && slot.calls.load() != 0; waited_ms += 5) {
        Sleep(5);
    }
    slot.claimed.store(0);
}

// Whether a loaded service calls your version right now. The service can load and unload while you run. Check each
// time you need to know, not once. False while a service is loaded means it does not serve your version. Your header
// or the service is out of date.
inline bool served(const Block& block, uint32_t version = MOMENT_VERSION) {
    const uint32_t newest = block.newest_served.load();
    return newest != 0 && block.oldest_served.load() <= version && version <= newest;
}

} // namespace good_render
