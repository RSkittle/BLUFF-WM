const std = @import("std");
const config = @import("config.zig");
const features = @import("features");
const compositor = @import("compositor.zig");

extern "c" fn getenv(name: [*:0]const u8) ?[*:0]const u8;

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
    const config_dir = try std.fmt.allocPrint(allocator, "{s}/.config/bluff", .{home});
    defer allocator.free(config_dir);
    const cfg_path = try std.fmt.allocPrint(allocator, "{s}/cfg.zon", .{config_dir});
    defer allocator.free(cfg_path);
    const apps_path = try std.fmt.allocPrint(allocator, "{s}/apc.zon", .{config_dir});
    defer allocator.free(apps_path);
    const portal_path = try std.fmt.allocPrint(allocator, "{s}/portal.zon", .{config_dir});
    defer allocator.free(portal_path);

    const cfg = try config.loadConfig(allocator, cfg_path);
    _ = cfg;
    const apps = config.defaultApps(allocator, apps_path);
    _ = apps;
    const portal = config.portalConfig(allocator, portal_path);
    _ = portal;

    if (features.check) {
        std.debug.print("BLUFF-WM configuration and compositor modules are ready.\n", .{});
        return;
    }

    const result = compositor.run();
    if (result != 0) return error.CompositorFailed;
}
