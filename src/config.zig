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

pub const Config = struct {
    mod_key: []const u8 = "Super",
    terminal: []const u8 = "alacritty",
    gap: Gap = .{},
    focus_follows_pointer: bool = true,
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

fn valueAfter(source: []const u8, key: []const u8) ?[]const u8 {
    var lines = std.mem.splitScalar(u8, source, '\n');
    while (lines.next()) |line| {
        const trimmed = std.mem.trim(u8, line, " \t\r");
        if (!std.mem.startsWith(u8, trimmed, key)) continue;
        var suffix = trimLeading(trimmed[key.len..], " \t:");
        if (suffix.len > 0 and suffix[0] == '=') suffix = trimLeading(suffix[1..], " \t");
        if (suffix.len == 0) continue;
        if (suffix[0] == '"' or suffix[0] == '\'') {
            const quote = suffix[0];
            var end: usize = 1;
            while (end < suffix.len and suffix[end] != quote) : (end += 1) {}
            if (end > 1) return suffix[1..end];
        }
        if (suffix.len >= 1 and suffix[0] == '.') continue;
        return suffix;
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
    var config = Config{};
    const data = readFileAlloc(std.heap.page_allocator, path, 64 * 1024) orelse return config;
    defer std.heap.page_allocator.free(data);
    if (valueAfter(data, ".mod_key")) |value| config.mod_key = try allocator.dupe(u8, value);
    if (valueAfter(data, ".outer_gap")) |value| config.gap.outer = std.fmt.parseInt(i32, value, 10) catch config.gap.outer;
    if (valueAfter(data, ".inner_gap")) |value| config.gap.inner = std.fmt.parseInt(i32, value, 10) catch config.gap.inner;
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
}
