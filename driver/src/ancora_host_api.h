// ancora_host_api.h
// C ABI between the fixed loader (driver_ancora.dll) and the hot swappable
// logic (ancora_logic.dll). The loader owns the hooks and forwards events; the
// logic owns all behaviour. Bump ANCORA_API_VERSION on any layout or meaning change.
// Version 2: driver_dir is UTF-8; init only checks and prepares, start() begins
// the work (shared memory, config) once the previous logic has shut down, so two
// logic instances never write the panel's shared state at the same time.
// Version 3: on_scalar sends its own value itself (under the logic's lock, so a
// repush from another thread can never be overtaken by a stale value) and returns
// the driver's result; send_scalar returns the driver's result; quiesce() runs
// before the loader takes its exclusive lock, so file work never holds up the
// input updates of every driver in vrserver.
// Version 4: get_pose, for the tilt stick (ancora_tilt.h).
// Version 5: on_pose, device_of and send_pose, to play with one controller (ancora_twin.h).

#pragma once
#include <cstdint>

#define ANCORA_API_VERSION 5

enum AncoraComponentKind { ANCORA_BOOL = 0, ANCORA_SCALAR = 1 };

struct AncoraHost {
    uint32_t version;
    const char* driver_dir;        // driver root, UTF-8, no trailing slash
    void (*log)(const char* msg);
    // property reads on a component's container
    int32_t (*get_int_prop)(uint64_t container, int32_t prop);
    uint32_t (*get_string_prop)(uint64_t container, int32_t prop, char* buf, uint32_t size);
    // send a value through the original (unhooked) update calls
    // returns the driver's EVRInputError
    int32_t (*send_scalar)(void* iface, uint64_t handle, float value, double time_offset);
    void (*send_bool)(void* iface, uint64_t handle, bool value, double time_offset);
    // the raw pose of the device a container belongs to, as a row major 3x4 matrix;
    // false when it has no valid one now. Only from on_frame
    bool (*get_pose)(uint64_t container, float m[12]);
    // the index of the device a container belongs to, -1 = none. Only from on_frame
    int32_t (*device_of)(uint64_t container);
    // a vr::DriverPose_t for device, through the original (unhooked) call, as the driver
    // that reported device's poses before, or via's when it never had one
    void (*send_pose)(uint32_t device, uint32_t via, const void* pose);
};

struct AncoraLogic {
    uint32_t version;
    // begin: called once, after the previous logic's shutdown, before any other call
    void (*start)(uint32_t generation);
    // a component was created (also replayed for existing ones after a reload)
    void (*on_create)(int kind, uint64_t container, const char* name, uint64_t handle, void* iface);
    // on_bool: the logic may rewrite *value before the loader forwards it
    void (*on_bool)(void* iface, uint64_t handle, bool* value, double time_offset);
    // on_scalar: -1 = not handled, the loader forwards *value; 0 or more = the logic
    // sent the value itself through send_scalar, and this is the driver's result
    int32_t (*on_scalar)(void* iface, uint64_t handle, float* value, double time_offset);
    void (*on_frame)();            // once per server frame
    // a driver reports device's pose (a vr::DriverPose_t): true = the loader drops it
    bool (*on_pose)(uint32_t device, const void* pose);
    // before the loader's exclusive lock, with updates still running: stop background
    // threads and finish file work. Called once; shutdown() follows under the lock
    void (*quiesce)();
    void (*shutdown)();            // before unload; must stop touching the host
};

// exported by the logic dll as "ancora_logic_init"; must not touch shared state
typedef const AncoraLogic* (*AncoraLogicInitFn)(const AncoraHost* host);
