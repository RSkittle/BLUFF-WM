const std = @import("std");
const config = @import("config.zig");
const features = @import("features");
const compositor = @import("compositor.zig");

extern "c" fn getenv(name: [*:0]const u8) ?[*:0]const u8;
extern "c" fn setenv(name: [*:0]const u8, value: [*:0]const u8, overwrite: c_int) c_int;
extern "c" fn bluff_ensure_config() c_int;

fn setEnvValue(name: [*:0]const u8, value: []const u8) !void {
    var value_z: [4096:0]u8 = undefined;
    if (value.len >= value_z.len) return error.ConfigValueTooLong;
    @memcpy(value_z[0..value.len], value);
    value_z[value.len] = 0;
    if (setenv(name, value_z[0..value.len :0], 1) != 0) return error.EnvironmentSetupFailed;
}

pub fn main() !void {
    const allocator = std.heap.page_allocator;

    if (features.help) {
        std.debug.print(
            "BLUFF-WM 0.1.0\nUsage: zig build run [build options]\n\nFeatures:\n  xwayland={}\n  animations={}\n  blur={}\n  transparency={}",
            .{ features.xwayland, features.animations, features.blur, features.transparency },
        );
        return;
    }

    const home_ptr = getenv("HOME");
    const home = if (home_ptr) |value| std.mem.span(value) else ".";
    if (bluff_ensure_config() != 0) return error.ConfigDirectoryUnavailable;
    const xdg_ptr = getenv("XDG_CONFIG_HOME");
    const xdg = if (xdg_ptr) |value| std.mem.span(value) else "";
    const config_base = if (xdg.len > 0 and xdg[0] == '/') xdg else try std.fmt.allocPrint(allocator, "{s}/.config", .{home});
    defer if (!(xdg.len > 0 and xdg[0] == '/')) allocator.free(config_base);
    const config_dir = try std.fmt.allocPrint(allocator, "{s}/bluff", .{config_base});
    defer allocator.free(config_dir);
    const cfg_path = try std.fmt.allocPrint(allocator, "{s}/cfg.zon", .{config_dir});
    defer allocator.free(cfg_path);
    const apps_path = try std.fmt.allocPrint(allocator, "{s}/apc.zon", .{config_dir});
    defer allocator.free(apps_path);
    const portal_path = try std.fmt.allocPrint(allocator, "{s}/portal.zon", .{config_dir});
    defer allocator.free(portal_path);

    const cfg = try config.loadConfig(allocator, cfg_path);
    const apps = config.defaultApps(allocator, apps_path);
    const portal = config.portalConfig(allocator, portal_path);
    _ = portal;

    const app_env = .{
        .{ "BLUFF_MOD_KEY", cfg.mod_key },
        .{ "BLUFF_TERMINAL", apps.terminal },
        .{ "BLUFF_FILE_MANAGER", apps.file_manager },
        .{ "BLUFF_BROWSER", apps.browser },
        .{ "BLUFF_EDITOR", apps.editor },
        .{ "BLUFF_LAUNCHER", apps.launcher },
    };
    inline for (app_env) |entry| {
        try setEnvValue(entry[0], entry[1]);
    }

    if (features.check) {
        std.debug.print("BLUFF-WM configuration and compositor modules are ready.\n", .{});
        return;
    }

    const result = compositor.run();
    if (result != 0) return error.CompositorFailed;
}
