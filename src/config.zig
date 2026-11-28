const std = @import("std");

const CFile = opaque {};

extern "c" fn fopen(path: [*:0]const u8, mode: [*:0]const u8) ?*CFile;
extern "c" fn fread(buffer: [*]u8, size: usize, count: usize, file: *CFile) usize;
extern "c" fn fgetc(file: *CFile) c_int;
extern "c" fn ferror(file: *CFile) c_int;
extern "c" fn fclose(file: *CFile) c_int;

pub const Gap = struct {
    outer: i32 = 8,
    inner: i32 = 8,
};

pub const Bindings = struct {
    overview: []const u8 = "MOD+O",
    cheatsheet: []const u8 = "MOD+F1",
    terminal: []const u8 = "MOD+T",
    terminal_return: []const u8 = "MOD+Return",
    file_manager: []const u8 = "MOD+E",
    file_manager_alt: []const u8 = "MOD+F",
    browser: []const u8 = "MOD+B",
    launcher: []const u8 = "MOD+Space",
    editor: []const u8 = "MOD+Shift+E",
    close_window: []const u8 = "MOD+Q",
    quit: []const u8 = "MOD+Shift+Q",
    focus_left: []const u8 = "MOD+Left",
    focus_right: []const u8 = "MOD+Right",
    move_left: []const u8 = "MOD+Shift+Left",
    move_right: []const u8 = "MOD+Shift+Right",
    focus_next: []const u8 = "MOD+Tab",
    resize_width_increase: []const u8 = "MOD+Equals",
    resize_width_decrease: []const u8 = "MOD+Minus",
    resize_height_increase: []const u8 = "MOD+Shift+Equals",
    resize_height_decrease: []const u8 = "MOD+Shift+Minus",
    workspace_1: []const u8 = "MOD+1",
    workspace_2: []const u8 = "MOD+2",
    workspace_3: []const u8 = "MOD+3",
    workspace_4: []const u8 = "MOD+4",
    workspace_5: []const u8 = "MOD+5",
    workspace_6: []const u8 = "MOD+6",
    workspace_7: []const u8 = "MOD+7",
    workspace_8: []const u8 = "MOD+8",
    workspace_9: []const u8 = "MOD+9",
};

pub const Config = struct {
    mod_key: []const u8 = "Super",
    gap: Gap = .{},
    focus_follows_pointer: bool = true,
    show_cheatsheet_on_startup: bool = true,
    binds: Bindings = .{},
    autostart: []const []const u8 = &.{},
};

pub const DefaultApps = struct {
    file_manager: []const u8 = "thunar",
    browser: []const u8 = "zen-browser",
    terminal: []const u8 = "alacritty",
    editor: []const u8 = "emacs",
    launcher: []const u8 = "rofi -show drun",
};

pub const PortalConfig = struct {
    backend: []const u8 = "wlr",
    gtk_fallback: bool = true,
};

pub fn isNestedBackend(backends: ?[]const u8, has_wayland_display: bool, has_x_display: bool) bool {
    if (backends) |value| {
        var iterator = std.mem.tokenizeScalar(u8, value, ',');
        while (iterator.next()) |backend| {
            if (std.mem.eql(u8, backend, "wayland") or std.mem.eql(u8, backend, "x11"))
                return true;
        }
        return false;
    }
    return has_wayland_display or has_x_display;
}

pub fn defaultNestedBackend(
    backends: ?[]const u8,
    wayland_display: ?[]const u8,
    x_display: ?[]const u8,
) ?[]const u8 {
    if (backends) |value| {
        if (value.len > 0) return null;
    }
    if (wayland_display) |value| {
        if (value.len > 0) return "wayland";
    }
    if (x_display) |value| {
        if (value.len > 0) return "x11";
    }
    return null;
}

pub fn useAlternateModifier(test_mode: ?[]const u8, nested_backend: bool) bool {
    const value = test_mode orelse return nested_backend;
    return std.mem.eql(u8, value, "1") or
        std.ascii.eqlIgnoreCase(value, "true") or
        std.ascii.eqlIgnoreCase(value, "yes");
}

fn valueAfter(source: []const u8, key: []const u8) ?[]const u8 {
    var lines = std.mem.splitScalar(u8, source, '\n');
    while (lines.next()) |line| {
        const trimmed = std.mem.trim(u8, line, " \t\r");
        if (!std.mem.startsWith(u8, trimmed, key)) continue;
        if (trimmed.len > key.len and
            std.mem.indexOfScalar(u8, " \t:=", trimmed[key.len]) == null) continue;
        var suffix = trimLeading(trimmed[key.len..], " \t:=");
        if (suffix.len > 0 and suffix[0] == '=') suffix = trimLeading(suffix[1..], " \t");
        if (suffix.len == 0) continue;
        if (suffix[0] == '"' or suffix[0] == '\'') {
            const quote = suffix[0];
            var end: usize = 1;
            while (end < suffix.len and suffix[end] != quote) : (end += 1) {}
            if (end > 1) return suffix[1..end];
        }
        if (suffix.len >= 1 and suffix[0] == '.') continue;
        return std.mem.trim(u8, suffix, " \t,\r");
    }
    return null;
}

fn trimLeading(value: []const u8, characters: []const u8) []const u8 {
    var start: usize = 0;
    while (start < value.len) {
        var matched = false;
        for (characters) |character| {
            if (value[start] == character) {
                matched = true;
                break;
            }
        }
        if (!matched) break;
        start += 1;
    }
    return value[start..];
}

fn readFileAlloc(allocator: std.mem.Allocator, path: []const u8, limit: usize) ?[]u8 {
    var path_z: [4096:0]u8 = undefined;
    if (path.len >= path_z.len) return null;
    @memcpy(path_z[0..path.len], path);
    path_z[path.len] = 0;
    const file = fopen(path_z[0..path.len :0], "rb") orelse return null;
    defer _ = fclose(file);

    const buffer = allocator.alloc(u8, limit) catch return null;
    const length = fread(buffer.ptr, 1, limit, file);
    if (ferror(file) != 0 or fgetc(file) != -1) {
        allocator.free(buffer);
        return null;
    }
    return allocator.realloc(buffer, length) catch {
        allocator.free(buffer);
        return null;
    };
}

pub fn loadConfig(allocator: std.mem.Allocator, path: []const u8) !Config {
    const data = readFileAlloc(std.heap.page_allocator, path, 64 * 1024) orelse return Config{};
    defer std.heap.page_allocator.free(data);
    return parseConfig(allocator, data);
}

fn assignString(allocator: std.mem.Allocator, source: []const u8, key: []const u8, target: *[]const u8) !void {
    if (valueAfter(source, key)) |value| target.* = try allocator.dupe(u8, value);
}

fn autostartValues(allocator: std.mem.Allocator, source: []const u8) ![]const []const u8 {
    var lines = std.mem.splitScalar(u8, source, '\n');
    var array_start: ?usize = null;
    var offset: usize = 0;
    while (lines.next()) |line| {
        const trimmed = std.mem.trim(u8, line, " \t\r");
        if (trimmed.len > ".autostart".len and
            std.mem.startsWith(u8, trimmed, ".autostart") and
            std.mem.indexOfScalar(u8, " \t:=", trimmed[".autostart".len]) != null)
        {
            if (std.mem.indexOfScalar(u8, trimmed, '{')) |brace| {
                array_start = offset + brace + 1;
                break;
            }
        }
        offset += line.len + 1;
    }
    const start = array_start orelse return &.{};
    var end = start;
    while (end < source.len and source[end] != '}') : (end += 1) {}
    if (end == source.len) return &.{};

    var count: usize = 0;
    var cursor = start;
    while (cursor < end) {
        if (source[cursor] == '"' or source[cursor] == '\'') {
            const quote = source[cursor];
            cursor += 1;
            const value_start = cursor;
            while (cursor < end and source[cursor] != quote) {
                if (source[cursor] == '\\' and cursor + 1 < end) cursor += 1;
                cursor += 1;
            }
            if (cursor >= end) return error.InvalidAutostartArray;
            if (cursor > value_start) count += 1;
        }
        cursor += 1;
    }

    const commands = try allocator.alloc([]const u8, count);
    cursor = start;
    var index: usize = 0;
    while (cursor < end) {
        if (source[cursor] == '"' or source[cursor] == '\'') {
            const quote = source[cursor];
            cursor += 1;
            const value_start = cursor;
            while (cursor < end and source[cursor] != quote) {
                if (source[cursor] == '\\' and cursor + 1 < end) cursor += 1;
                cursor += 1;
            }
            if (cursor >= end) return error.InvalidAutostartArray;
            if (cursor > value_start) {
                commands[index] = try allocator.dupe(u8, source[value_start..cursor]);
                index += 1;
            }
        }
        cursor += 1;
    }
    return commands;
}

pub fn parseConfig(allocator: std.mem.Allocator, source: []const u8) !Config {
    var config = Config{};
    try assignString(allocator, source, ".mod_key", &config.mod_key);
    if (valueAfter(source, ".outer_gap")) |value|
        config.gap.outer = std.fmt.parseInt(i32, value, 10) catch config.gap.outer;
    if (valueAfter(source, ".inner_gap")) |value|
        config.gap.inner = std.fmt.parseInt(i32, value, 10) catch config.gap.inner;
    if (valueAfter(source, ".focus_follows_pointer")) |value|
        config.focus_follows_pointer = std.mem.eql(u8, value, "true");
    if (valueAfter(source, ".show_cheatsheet_on_startup")) |value|
        config.show_cheatsheet_on_startup = std.mem.eql(u8, value, "true");
    config.autostart = try autostartValues(allocator, source);

    inline for (.{ "overview", "cheatsheet", "terminal", "terminal_return", "file_manager", "file_manager_alt", "browser", "launcher", "editor", "close_window", "quit", "focus_left", "focus_right", "move_left", "move_right", "focus_next", "resize_width_increase", "resize_width_decrease", "resize_height_increase", "resize_height_decrease", "workspace_1", "workspace_2", "workspace_3", "workspace_4", "workspace_5", "workspace_6", "workspace_7", "workspace_8", "workspace_9" }) |field| {
        try assignString(allocator, source, "." ++ field, &@field(config.binds, field));
    }
    return config;
}

pub fn defaultApps(allocator: std.mem.Allocator, path: []const u8) DefaultApps {
    var apps = DefaultApps{};
    const data = readFileAlloc(std.heap.page_allocator, path, 64 * 1024) orelse return apps;
    defer std.heap.page_allocator.free(data);
    if (valueAfter(data, ".file_manager")) |value| apps.file_manager = allocator.dupe(u8, value) catch apps.file_manager;
    if (valueAfter(data, ".browser")) |value| apps.browser = allocator.dupe(u8, value) catch apps.browser;
    if (valueAfter(data, ".terminal")) |value| apps.terminal = allocator.dupe(u8, value) catch apps.terminal;
    if (valueAfter(data, ".editor")) |value| apps.editor = allocator.dupe(u8, value) catch apps.editor;
    if (valueAfter(data, ".launcher")) |value| apps.launcher = allocator.dupe(u8, value) catch apps.launcher;
    return apps;
}

pub fn portalConfig(allocator: std.mem.Allocator, path: []const u8) PortalConfig {
    var portal = PortalConfig{};
    const data = readFileAlloc(std.heap.page_allocator, path, 64 * 1024) orelse return portal;
    defer std.heap.page_allocator.free(data);
    if (valueAfter(data, ".backend")) |value| portal.backend = allocator.dupe(u8, value) catch portal.backend;
    if (valueAfter(data, ".gtk_fallback")) |value|
        portal.gtk_fallback = std.mem.eql(u8, value, "true");
    return portal;
}

test "defaults match README" {
    const apps = DefaultApps{};
    const config = Config{};
    try std.testing.expectEqualStrings("thunar", apps.file_manager);
    try std.testing.expectEqualStrings("zen-browser", apps.browser);
    try std.testing.expectEqualStrings("alacritty", apps.terminal);
    try std.testing.expectEqualStrings("emacs", apps.editor);
    try std.testing.expectEqualStrings("rofi -show drun", apps.launcher);
    try std.testing.expectEqualStrings("Super", config.mod_key);
    try std.testing.expect(config.show_cheatsheet_on_startup);
    try std.testing.expectEqual(@as(usize, 0), config.autostart.len);
    try std.testing.expectEqualStrings("MOD+O", config.binds.overview);
    try std.testing.expectEqualStrings("MOD+T", config.binds.terminal);
    try std.testing.expectEqualStrings("MOD+E", config.binds.file_manager);
    try std.testing.expectEqualStrings("MOD+Q", config.binds.close_window);
    try std.testing.expectEqualStrings("MOD+Equals", config.binds.resize_width_increase);
    try std.testing.expectEqualStrings("MOD+Shift+Minus", config.binds.resize_height_decrease);
    try std.testing.expectEqualStrings("MOD+9", config.binds.workspace_9);
}

test "config parser reads scalar and binding values" {
    var arena = std.heap.ArenaAllocator.init(std.testing.allocator);
    defer arena.deinit();
    const config = try parseConfig(arena.allocator(),
        \\.{
        \\    .mod_key = "Alt",
        \\    .outer_gap = 12,
        \\    .inner_gap = 5,
        \\    .focus_follows_pointer = false,
        \\    .show_cheatsheet_on_startup = false,
        \\    .autostart = .{
        \\        "waybar",
        \\        "nm-applet --indicator",
        \\    },
        \\    .binds = .{
        \\        .overview = "Alt+O",
        \\        .resize_height_increase = "Alt+Shift+Equals",
        \\    },
        \\}
    );
    try std.testing.expectEqualStrings("Alt", config.mod_key);
    try std.testing.expectEqual(@as(i32, 12), config.gap.outer);
    try std.testing.expectEqual(@as(i32, 5), config.gap.inner);
    try std.testing.expect(!config.focus_follows_pointer);
    try std.testing.expect(!config.show_cheatsheet_on_startup);
    try std.testing.expectEqual(@as(usize, 2), config.autostart.len);
    try std.testing.expectEqualStrings("waybar", config.autostart[0]);
    try std.testing.expectEqualStrings("nm-applet --indicator", config.autostart[1]);
    try std.testing.expectEqualStrings("Alt+O", config.binds.overview);
    try std.testing.expectEqualStrings("Alt+Shift+Equals", config.binds.resize_height_increase);
}

test "nested test mode selects alternate modifier backends" {
    try std.testing.expect(isNestedBackend("wayland", false, false));
    try std.testing.expect(isNestedBackend("headless,x11", false, false));
    try std.testing.expect(isNestedBackend(null, true, false));
    try std.testing.expect(!isNestedBackend("headless", true, false));
    try std.testing.expect(useAlternateModifier(null, true));
    try std.testing.expect(useAlternateModifier("yes", false));
    try std.testing.expect(!useAlternateModifier("0", true));
}

test "nested display selects a default backend unless explicitly configured" {
    try std.testing.expectEqualStrings(
        "wayland",
        defaultNestedBackend(null, "wayland-0", ":0").?,
    );
    try std.testing.expectEqualStrings(
        "x11",
        defaultNestedBackend(null, null, ":0").?,
    );
    try std.testing.expect(defaultNestedBackend("headless", "wayland-0", null) == null);
    try std.testing.expect(defaultNestedBackend(null, null, null) == null);
}
