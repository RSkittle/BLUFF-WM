const std = @import("std");
const config = @import("config.zig");
const features = @import("features");
const compositor = @import("compositor.zig");

pub fn main() !void {
    var gpa = std.heap.GeneralPurposeAllocator(.{}){};
    defer _ = gpa.deinit();
    const allocator = gpa.allocator();

    var args = try std.process.argsWithAllocator(allocator);
    defer args.deinit();
    _ = args.next();
    var show_help = false;
    var check = false;
    while (args.next()) |arg| {
        if (std.mem.eql(u8, arg, "--help") or std.mem.eql(u8, arg, "-h")) show_help = true;
        if (std.mem.eql(u8, arg, "--check")) check = true;
    }

    if (show_help) {
        try std.io.getStdOut().writer().print(
            "BLUFF-WM 0.1.0\nUsage: bluff-wm [--check]\n\nFeatures:\n  xwayland={}\n  animations={}\n  blur={}\n  transparency={}\n",
            .{ features.xwayland, features.animations, features.blur, features.transparency },
        );
        return;
    }

    const home = std.process.getEnvVarOwned(allocator, "HOME") catch ".";
    defer if (!std.mem.eql(u8, home, ".")) allocator.free(home);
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

    if (check) {
        try std.io.getStdOut().writer().writeAll("BLUFF-WM configuration and compositor modules are ready.\n");
        return;
    }

    const result = compositor.run();
    if (result != 0) return error.CompositorFailed;
}
