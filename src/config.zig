const std = @import("std");

pub const Gap = struct {
    outer: i32 = 8,
    inner: i32 = 8,
};

pub const Config = struct {
    mod_key: []const u8 = "Alt",
    terminal: []const u8 = "alacritty",
    gap: Gap = .{},
    focus_follows_pointer: bool = true,
};

pub const DefaultApps = struct {
    file_manager: []const u8 = "thunar",
    browser: []const u8 = "zen-browser",
    terminal: []const u8 = "alacritty",
    editor: []const u8 = "emacs",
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
        var suffix = std.mem.trimLeft(u8, trimmed[key.len..], " \t:");
        if (suffix.len > 0 and suffix[0] == '=') suffix = std.mem.trimLeft(u8, suffix[1..], " \t");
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

pub fn loadConfig(allocator: std.mem.Allocator, path: []const u8) !Config {
    var config = Config{};
    const data = std.fs.cwd().readFileAlloc(std.heap.page_allocator, path, 64 * 1024) catch return config;
    defer std.heap.page_allocator.free(data);
    if (valueAfter(data, ".mod_key")) |value| config.mod_key = try allocator.dupe(u8, value);
    if (valueAfter(data, ".outer_gap")) |value| config.gap.outer = std.fmt.parseInt(i32, value, 10) catch config.gap.outer;
    if (valueAfter(data, ".inner_gap")) |value| config.gap.inner = std.fmt.parseInt(i32, value, 10) catch config.gap.inner;
    return config;
}

pub fn defaultApps(allocator: std.mem.Allocator, path: []const u8) DefaultApps {
    var apps = DefaultApps{};
    const data = std.fs.cwd().readFileAlloc(std.heap.page_allocator, path, 64 * 1024) catch return apps;
    defer std.heap.page_allocator.free(data);
    if (valueAfter(data, ".file_manager")) |value| apps.file_manager = allocator.dupe(u8, value) catch apps.file_manager;
    if (valueAfter(data, ".browser")) |value| apps.browser = allocator.dupe(u8, value) catch apps.browser;
    if (valueAfter(data, ".terminal")) |value| apps.terminal = allocator.dupe(u8, value) catch apps.terminal;
    if (valueAfter(data, ".editor")) |value| apps.editor = allocator.dupe(u8, value) catch apps.editor;
    return apps;
}

pub fn portalConfig(allocator: std.mem.Allocator, path: []const u8) PortalConfig {
    var portal = PortalConfig{};
    const data = std.fs.cwd().readFileAlloc(std.heap.page_allocator, path, 64 * 1024) catch return portal;
    defer std.heap.page_allocator.free(data);
    if (valueAfter(data, ".backend")) |value| portal.backend = allocator.dupe(u8, value) catch portal.backend;
    if (valueAfter(data, ".gtk_fallback")) |value|
        portal.gtk_fallback = std.mem.eql(u8, value, "true");
    return portal;
}

test "defaults match README" {
    const apps = DefaultApps{};
    try std.testing.expectEqualStrings("thunar", apps.file_manager);
    try std.testing.expectEqualStrings("zen-browser", apps.browser);
    try std.testing.expectEqualStrings("alacritty", apps.terminal);
    try std.testing.expectEqualStrings("emacs", apps.editor);
}
