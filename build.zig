const std = @import("std");
const builtin = @import("builtin");

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const xwayland = b.option(bool, "xwayland", "Enable XWayland support") orelse true;
    const animations = b.option(bool, "animations", "Enable window animations") orelse true;
    const blur = b.option(bool, "blur", "Enable blur effects") orelse true;
    const transparency = b.option(bool, "transparency", "Enable transparency") orelse true;
    const check = b.option(bool, "check", "Validate configuration without starting the compositor") orelse false;
    const help = b.option(bool, "help", "Print build feature settings") orelse false;
    const wlroots_pkg = b.option([]const u8, "wlroots-pkg", "wlroots pkg-config package name") orelse "wlroots";
    const wlroots_020 = std.mem.eql(u8, wlroots_pkg, "wlroots-0.20");

    const exe = if (builtin.zig_version.minor >= 15)
        b.addExecutable(.{
            .name = "bluff-wm",
            .root_module = b.createModule(.{
                .root_source_file = b.path("src/main.zig"),
                .target = target,
                .optimize = optimize,
            }),
        })
    else
        b.addExecutable(.{
            .name = "bluff-wm",
            .root_source_file = b.path("src/main.zig"),
            .target = target,
            .optimize = optimize,
        });
    const xwayland_macro = if (xwayland) "-DBLUFF_FEATURE_XWAYLAND=1" else "-DBLUFF_FEATURE_XWAYLAND=0";
    const animation_macro = if (animations) "-DBLUFF_FEATURE_ANIMATIONS=1" else "-DBLUFF_FEATURE_ANIMATIONS=0";
    const blur_macro = if (blur) "-DBLUFF_FEATURE_BLUR=1" else "-DBLUFF_FEATURE_BLUR=0";
    const transparency_macro = if (transparency) "-DBLUFF_FEATURE_TRANSPARENCY=1" else "-DBLUFF_FEATURE_TRANSPARENCY=0";
    const wlroots_version_macro = if (wlroots_020) "-DBLUFF_WLROOTS_020=1" else "-DBLUFF_WLROOTS_020=0";
    const c_source: std.Build.Module.CSourceFile = .{
        .file = b.path("src/compositor.c"),
        .flags = &.{ "-std=c11", "-D_GNU_SOURCE", "-DWLR_USE_UNSTABLE", "-I/usr/include/pixman-1", "-I/usr/include/libdrm", xwayland_macro, animation_macro, blur_macro, transparency_macro, wlroots_version_macro },
    };
    if (builtin.zig_version.minor >= 15) {
        exe.root_module.link_libc = true;
        exe.root_module.addIncludePath(b.path("src/protocol"));
        exe.root_module.linkSystemLibrary(wlroots_pkg, .{ .use_pkg_config = .force });
        exe.root_module.linkSystemLibrary("freetype2", .{ .use_pkg_config = .force });
        exe.root_module.linkSystemLibrary("fontconfig", .{ .use_pkg_config = .force });
        exe.root_module.linkSystemLibrary("wayland-server", .{});
        exe.root_module.linkSystemLibrary("xkbcommon", .{});
        exe.root_module.addCSourceFile(c_source);
    } else {
        exe.linkLibC();
        exe.addIncludePath(b.path("src/protocol"));
        exe.linkSystemLibrary2(wlroots_pkg, .{ .use_pkg_config = .force });
        exe.linkSystemLibrary2("freetype2", .{ .use_pkg_config = .force });
        exe.linkSystemLibrary2("fontconfig", .{ .use_pkg_config = .force });
        exe.linkSystemLibrary("wayland-server");
        exe.linkSystemLibrary("xkbcommon");
        exe.addCSourceFile(c_source);
    }

    const options = b.addOptions();
    options.addOption(bool, "xwayland", xwayland);
    options.addOption(bool, "animations", animations);
    options.addOption(bool, "blur", blur);
    options.addOption(bool, "transparency", transparency);
    options.addOption(bool, "check", check);
    options.addOption(bool, "help", help);
    exe.root_module.addImport("features", options.createModule());

    b.installArtifact(exe);

    const run = b.addRunArtifact(exe);
    run.step.dependOn(b.getInstallStep());
    b.step("run", "Run BLUFF-WM").dependOn(&run.step);

    const unit_tests = if (builtin.zig_version.minor >= 15)
        b.addTest(.{
            .root_module = b.createModule(.{
                .root_source_file = b.path("src/root.zig"),
                .target = target,
                .optimize = optimize,
            }),
        })
    else
        b.addTest(.{
            .root_source_file = b.path("src/root.zig"),
            .target = target,
            .optimize = optimize,
        });
    if (builtin.zig_version.minor >= 15) {
        unit_tests.root_module.link_libc = true;
    } else {
        unit_tests.linkLibC();
    }
    const run_tests = b.addRunArtifact(unit_tests);
    b.step("test", "Run unit tests").dependOn(&run_tests.step);
}
