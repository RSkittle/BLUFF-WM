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

fn setEnvInt(name: [*:0]const u8, value: i32) !void {
    var buffer: [32]u8 = undefined;
    try setEnvValue(name, try std.fmt.bufPrint(&buffer, "{d}", .{value}));
}

fn getEnv(name: [*:0]const u8) ?[]const u8 {
    const value = getenv(name) orelse return null;
    return std.mem.span(value);
}

fn isNestedBackend() bool {
    return config.isNestedBackend(
        getEnv("WLR_BACKENDS"),
        getEnv("WAYLAND_DISPLAY") != null,
        getEnv("DISPLAY") != null,
    );
}

fn selectNestedBackend() !void {
    if (config.defaultNestedBackend(
        getEnv("WLR_BACKENDS"),
        getEnv("WAYLAND_DISPLAY"),
        getEnv("DISPLAY"),
    )) |backend| {
        try setEnvValue("WLR_BACKENDS", backend);
    }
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
    try selectNestedBackend();
    const nested_backend = isNestedBackend();
    const use_test_modifier =
        config.useAlternateModifier(getEnv("BLUFF_TEST_MODE"), nested_backend);
    const mod_key = if (use_test_modifier) "Alt" else cfg.mod_key;

    const app_env = .{
        .{ "BLUFF_MOD_KEY", mod_key },
        .{ "BLUFF_NESTED_MODE", if (nested_backend) "1" else "0" },
        .{ "BLUFF_FOCUS_FOLLOWS_POINTER", if (cfg.focus_follows_pointer) "1" else "0" },
        .{ "BLUFF_TERMINAL", apps.terminal },
        .{ "BLUFF_FILE_MANAGER", apps.file_manager },
        .{ "BLUFF_BROWSER", apps.browser },
        .{ "BLUFF_EDITOR", apps.editor },
        .{ "BLUFF_LAUNCHER", apps.launcher },
        .{ "BLUFF_BIND_OVERVIEW", cfg.binds.overview },
        .{ "BLUFF_BIND_CHEATSHEET", cfg.binds.cheatsheet },
        .{ "BLUFF_BIND_TERMINAL", cfg.binds.terminal },
        .{ "BLUFF_BIND_TERMINAL_RETURN", cfg.binds.terminal_return },
        .{ "BLUFF_BIND_FILE_MANAGER", cfg.binds.file_manager },
        .{ "BLUFF_BIND_FILE_MANAGER_ALT", cfg.binds.file_manager_alt },
        .{ "BLUFF_BIND_BROWSER", cfg.binds.browser },
        .{ "BLUFF_BIND_LAUNCHER", cfg.binds.launcher },
        .{ "BLUFF_BIND_EDITOR", cfg.binds.editor },
        .{ "BLUFF_BIND_CLOSE_WINDOW", cfg.binds.close_window },
        .{ "BLUFF_BIND_QUIT", cfg.binds.quit },
        .{ "BLUFF_BIND_FOCUS_LEFT", cfg.binds.focus_left },
        .{ "BLUFF_BIND_FOCUS_RIGHT", cfg.binds.focus_right },
        .{ "BLUFF_BIND_MOVE_LEFT", cfg.binds.move_left },
        .{ "BLUFF_BIND_MOVE_RIGHT", cfg.binds.move_right },
        .{ "BLUFF_BIND_FOCUS_NEXT", cfg.binds.focus_next },
        .{ "BLUFF_BIND_RESIZE_WIDTH_INCREASE", cfg.binds.resize_width_increase },
        .{ "BLUFF_BIND_RESIZE_WIDTH_DECREASE", cfg.binds.resize_width_decrease },
        .{ "BLUFF_BIND_RESIZE_HEIGHT_INCREASE", cfg.binds.resize_height_increase },
        .{ "BLUFF_BIND_RESIZE_HEIGHT_DECREASE", cfg.binds.resize_height_decrease },
        .{ "BLUFF_BIND_WORKSPACE_1", cfg.binds.workspace_1 },
        .{ "BLUFF_BIND_WORKSPACE_2", cfg.binds.workspace_2 },
        .{ "BLUFF_BIND_WORKSPACE_3", cfg.binds.workspace_3 },
        .{ "BLUFF_BIND_WORKSPACE_4", cfg.binds.workspace_4 },
        .{ "BLUFF_BIND_WORKSPACE_5", cfg.binds.workspace_5 },
        .{ "BLUFF_BIND_WORKSPACE_6", cfg.binds.workspace_6 },
        .{ "BLUFF_BIND_WORKSPACE_7", cfg.binds.workspace_7 },
        .{ "BLUFF_BIND_WORKSPACE_8", cfg.binds.workspace_8 },
        .{ "BLUFF_BIND_WORKSPACE_9", cfg.binds.workspace_9 },
    };
    inline for (app_env) |entry| {
        try setEnvValue(entry[0], entry[1]);
    }
    try setEnvInt("BLUFF_OUTER_GAP", cfg.gap.outer);
    try setEnvInt("BLUFF_INNER_GAP", cfg.gap.inner);
    try setEnvValue("BLUFF_SHOW_CHEATSHEET_ON_STARTUP", if (cfg.show_cheatsheet_on_startup) "1" else "0");
    try setEnvInt("BLUFF_AUTOSTART_COUNT", @intCast(cfg.autostart.len));
    for (cfg.autostart, 0..) |command, index| {
        const name = try std.fmt.allocPrint(allocator, "BLUFF_AUTOSTART_{d}", .{index});
        defer allocator.free(name);
        var name_z: [128:0]u8 = undefined;
        if (name.len >= name_z.len) return error.ConfigValueTooLong;
        @memcpy(name_z[0..name.len], name);
        name_z[name.len] = 0;
        try setEnvValue(name_z[0..name.len :0], command);
    }

    if (features.check) {
        std.debug.print("BLUFF-WM configuration and compositor modules are ready.\n", .{});
        return;
    }

    const result = compositor.run();
    if (result != 0) return error.CompositorFailed;
}
