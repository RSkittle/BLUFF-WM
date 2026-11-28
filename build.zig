const std = @import("std");

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const xwayland = b.option(bool, "xwayland", "Enable XWayland support") orelse true;
    const animations = b.option(bool, "animations", "Enable window animations") orelse true;
    const blur = b.option(bool, "blur", "Enable blur effects") orelse true;
    const transparency = b.option(bool, "transparency", "Enable transparency") orelse true;

    const exe = b.addExecutable(.{
        .name = "bluff-wm",
        .root_source_file = b.path("src/main.zig"),
        .target = target,
        .optimize = optimize,
    });
    exe.linkLibC();
    exe.addIncludePath(b.path("src/protocol"));
    exe.linkSystemLibrary("wlroots");
    exe.linkSystemLibrary("wayland-server");
    exe.linkSystemLibrary("xkbcommon");

    const options = b.addOptions();
    options.addOption(bool, "xwayland", xwayland);
    options.addOption(bool, "animations", animations);
    options.addOption(bool, "blur", blur);
    options.addOption(bool, "transparency", transparency);
    exe.root_module.addImport("features", options.createModule());

    b.installArtifact(exe);

    const run = b.addRunArtifact(exe);
    run.step.dependOn(b.getInstallStep());
    if (b.args) |args| run.addArgs(args);
    b.step("run", "Run BLUFF-WM").dependOn(&run.step);

    const unit_tests = b.addTest(.{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
        .optimize = optimize,
    });
    const run_tests = b.addRunArtifact(unit_tests);
    b.step("test", "Run unit tests").dependOn(&run_tests.step);
}
