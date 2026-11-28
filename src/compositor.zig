const std = @import("std");

pub const c = @cImport({
    @cDefine("WLR_USE_UNSTABLE", "");
    @cInclude("stdlib.h");
    @cInclude("wayland-server-core.h");
    @cInclude("wlr/backend.h");
    @cInclude("wlr/render/allocator.h");
    @cInclude("wlr/render/wlr_renderer.h");
    @cInclude("wlr/types/wlr_compositor.h");
    @cInclude("wlr/types/wlr_xdg_shell.h");
    @cInclude("wlr/types/wlr_output.h");
    @cInclude("wlr/types/wlr_output_layout.h");
    @cInclude("wlr/types/wlr_scene.h");
    @cInclude("wlr/types/wlr_seat.h");
    @cInclude("wlr/types/wlr_keyboard.h");
});

var current_server: ?*Server = null;

const Server = struct {
    display: *c.wl_display,
    backend: *c.wlr_backend,
    renderer: *c.wlr_renderer,
    allocator: *c.wlr_allocator,
    scene: *c.wlr_scene,
    output_layout: *c.wlr_output_layout,
    scene_layout: *c.wlr_scene_output_layout,
    seat: *c.wlr_seat,
    xdg_shell: *c.wlr_xdg_shell,
    new_output_listener: c.wl_listener,
    new_xdg_listener: c.wl_listener,
};

fn handleNewOutput(listener: ?*c.wl_listener, data: ?*anyopaque) callconv(.C) void {
    _ = listener;
    const output = @as(*c.wlr_output, @ptrCast(@alignCast(data.?)));
    const server = current_server orelse return;

    c.wlr_output_enable(output, true);
    var state: c.wlr_output_state = undefined;
    c.wlr_output_state_init(&state);
    defer c.wlr_output_state_finish(&state);
    c.wlr_output_state_set_enabled(&state, true);
    const preferred_mode = c.wlr_output_preferred_mode(output);
    if (preferred_mode == null) {
        c.wlr_output_state_set_custom_mode(&state, 1920, 1080, 60000);
    } else {
        c.wlr_output_state_set_mode(&state, preferred_mode);
    }
    _ = c.wlr_output_commit_state(output, &state);
    _ = c.wlr_output_layout_add_auto(server.output_layout, output);
    const scene_output = c.wlr_scene_output_create(server.scene, output);
    c.wlr_scene_output_layout_add_output(server.scene_layout, c.wlr_output_layout_get(server.output_layout, output), scene_output);

    const render_listener = std.heap.c_allocator.create(c.wl_listener) catch return;
    render_listener.* = std.mem.zeroes(c.wl_listener);
    render_listener.notify = renderFrame;
    c.wl_signal_add(&output.events.frame, render_listener);
}

fn renderFrame(listener: ?*c.wl_listener, data: ?*anyopaque) callconv(.C) void {
    _ = listener;
    const output = @as(*c.wlr_output, @ptrCast(@alignCast(data.?)));
    const server = current_server orelse return;
    const scene_output = c.wlr_scene_get_scene_output(server.scene, output);
    if (scene_output == null) return;
    var state: c.wlr_output_state = undefined;
    c.wlr_output_state_init(&state);
    defer c.wlr_output_state_finish(&state);
    _ = c.wlr_scene_output_build_state(scene_output, &state, null);
    _ = c.wlr_scene_output_commit(scene_output, null);
    c.wlr_output_schedule_frame(output);
}

fn handleNewXdgSurface(listener: ?*c.wl_listener, data: ?*anyopaque) callconv(.C) void {
    _ = listener;
    const server = current_server orelse return;
    const xdg_surface = @as(*c.wlr_xdg_surface, @ptrCast(@alignCast(data.?)));

    if (xdg_surface.role != c.WLR_XDG_SURFACE_ROLE_TOPLEVEL) return;
    const tree = c.wlr_scene_xdg_surface_create(&server.scene.tree, xdg_surface);
    if (tree == null) return;

    _ = c.wlr_xdg_surface_schedule_configure(xdg_surface);
}

fn handleMap(listener: ?*c.wl_listener, data: ?*anyopaque) callconv(.C) void {
    _ = listener;
    const surface = @as(*c.wlr_xdg_surface, @ptrCast(@alignCast(data.?)));
    _ = surface;
}

fn handleUnmap(listener: ?*c.wl_listener, data: ?*anyopaque) callconv(.C) void {
    _ = listener;
    const surface = @as(*c.wlr_xdg_surface, @ptrCast(@alignCast(data.?)));
    _ = surface;
}

pub fn run() !void {
    const display = c.wl_display_create();
    if (display == null) return error.WaylandDisplayUnavailable;

    var session: ?*c.wlr_session = null;
    const backend = c.wlr_backend_autocreate(display, &session);
    if (backend == null) {
        c.wl_display_destroy(display);
        return error.WlrootsBackendUnavailable;
    }
    const backend_ptr: *c.wlr_backend = @ptrCast(backend.?);

    const renderer = c.wlr_renderer_autocreate(backend_ptr);
    if (renderer == null) return error.RendererUnavailable;
    _ = c.wlr_renderer_init_wl_display(renderer, display);

    const allocator = c.wlr_allocator_autocreate(backend_ptr, renderer);
    if (allocator == null) return error.AllocatorUnavailable;

    const compositor = c.wlr_compositor_create(display, 6, renderer);
    if (compositor == null) return error.CompositorUnavailable;

    const scene = c.wlr_scene_create();
    if (scene == null) return error.SceneUnavailable;
    const output_layout = c.wlr_output_layout_create();
    if (output_layout == null) return error.OutputLayoutUnavailable;
    const scene_layout = c.wlr_scene_attach_output_layout(scene, output_layout);
    if (scene_layout == null) return error.SceneLayoutUnavailable;

    const seat = c.wlr_seat_create(display, "seat0");
    if (seat == null) return error.SeatUnavailable;
    const xdg_shell = c.wlr_xdg_shell_create(display, 6);
    if (xdg_shell == null) return error.XdgShellUnavailable;

    var server = Server{
        .display = display.?,
        .backend = backend.?,
        .renderer = renderer.?,
        .allocator = allocator.?,
        .scene = scene.?,
        .output_layout = output_layout.?,
        .scene_layout = scene_layout.?,
        .seat = seat.?,
        .xdg_shell = xdg_shell.?,
        .new_output_listener = std.mem.zeroes(c.wl_listener),
        .new_xdg_listener = std.mem.zeroes(c.wl_listener),
    };
    current_server = &server;

    server.new_output_listener.notify = handleNewOutput;
    c.wl_signal_add(&backend_ptr.events.new_output, &server.new_output_listener);
    server.new_xdg_listener.notify = handleNewXdgSurface;
    const xdg_shell_ptr: *c.wlr_xdg_shell = @ptrCast(xdg_shell.?);
    c.wl_signal_add(&xdg_shell_ptr.events.new_surface, &server.new_xdg_listener);

    const socket = c.wl_display_add_socket_auto(display);
    if (socket == null) return error.SocketUnavailable;
    _ = c.setenv("WAYLAND_DISPLAY", socket, 1);
    _ = c.wlr_backend_start(backend);
    c.wl_display_run(display);
    c.wl_display_destroy_clients(display);
    c.wl_display_destroy(display);
}
