#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <stdio.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include <xkbcommon/xkbcommon.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/session.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_shell.h>
#if BLUFF_FEATURE_XWAYLAND
#include <wlr/xwayland/xwayland.h>
#endif

struct server {
	struct wl_display *display;
	struct wlr_backend *backend;
	struct wlr_session *session;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_compositor *compositor;
	struct wlr_scene *scene;
	struct wlr_output_layout *output_layout;
	struct wlr_scene_output_layout *scene_layout;
	struct wlr_seat *seat;
	struct wlr_cursor *cursor;
	struct wlr_xcursor_manager *cursor_manager;
	struct wlr_xdg_shell *xdg_shell;
#if BLUFF_FEATURE_XWAYLAND
	struct wlr_xwayland *xwayland;
	struct wl_listener new_xwayland_surface;
#endif
	struct wl_list toplevels;
	struct wl_listener new_output;
	struct wl_listener new_xdg_surface;
	struct wl_listener new_input;
	struct wl_listener cursor_motion;
	struct wl_listener cursor_motion_absolute;
	struct wl_listener cursor_button;
	struct wl_listener cursor_axis;
	struct wl_listener cursor_frame;
	struct wl_listener request_cursor;
	struct wlr_keyboard *keyboard;
	int active_workspace;
};

struct toplevel {
	struct wl_list link;
	struct server *server;
	struct wlr_xdg_toplevel *xdg;
	struct wlr_scene_tree *scene;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener destroy;
	struct wl_listener commit;
	struct wl_listener request_maximize;
	struct wl_listener request_fullscreen;
	struct wl_listener request_minimize;
	bool mapped;
	int workspace;
};

static struct server *g_server;

static int ensure_directory(const char *path) {
	if (mkdir(path, 0700) == 0 || errno == EEXIST) return 0;
	return -1;
}

static int write_default_file(const char *directory, const char *name,
		const char *contents) {
	char path[4096];
	if (snprintf(path, sizeof(path), "%s/%s", directory, name) >= (int)sizeof(path))
		return -1;
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd < 0) return errno == EEXIST ? 0 : -1;
	size_t remaining = strlen(contents);
	const char *cursor = contents;
	while (remaining > 0) {
		ssize_t written = write(fd, cursor, remaining);
		if (written < 0 && errno == EINTR) continue;
		if (written <= 0) {
			close(fd);
			unlink(path);
			return -1;
		}
		cursor += written;
		remaining -= (size_t)written;
	}
	if (close(fd) != 0) {
		unlink(path);
		return -1;
	}
	return 0;
}

int bluff_ensure_config(void) {
	char config_home[4096];
	char config_dir[4096];
	const char *xdg = getenv("XDG_CONFIG_HOME");
	const char *home = getenv("HOME");
	if (xdg && xdg[0] == '/') {
		if (snprintf(config_home, sizeof(config_home), "%s", xdg) >= (int)sizeof(config_home))
			return -1;
	} else if (home && home[0]) {
		if (snprintf(config_home, sizeof(config_home), "%s/.config", home) >= (int)sizeof(config_home))
			return -1;
	} else {
		fprintf(stderr, "BLUFF-WM: HOME or absolute XDG_CONFIG_HOME is required\n");
		return -1;
	}
	if (ensure_directory(config_home) != 0) {
		fprintf(stderr, "BLUFF-WM: cannot create config directory %s: %s\n", config_home, strerror(errno));
		return -1;
	}
	if (snprintf(config_dir, sizeof(config_dir), "%s/bluff", config_home) >= (int)sizeof(config_dir))
		return -1;
	if (ensure_directory(config_dir) != 0) {
		fprintf(stderr, "BLUFF-WM: cannot create config directory %s: %s\n", config_dir, strerror(errno));
		return -1;
	}

	static const char cfg[] =
		".{\n"
		"    .mod_key = \"Super\",\n"
		"    .outer_gap = 8,\n"
		"    .inner_gap = 8,\n"
		"    .focus_follows_pointer = true,\n"
		"}\n";
	static const char apps[] =
		".{\n"
		"    .file_manager = \"thunar\",\n"
		"    .browser = \"zen-browser\",\n"
		"    .terminal = \"alacritty\",\n"
		"    .editor = \"emacs\",\n"
		"    .launcher = \"rofi -show drun\",\n"
		"}\n";
	static const char portal[] =
		".{\n"
		"    .backend = \"wlr\",\n"
		"    .gtk_fallback = true,\n"
		"}\n";
	if (write_default_file(config_dir, "cfg.zon", cfg) != 0 ||
		write_default_file(config_dir, "apc.zon", apps) != 0 ||
		write_default_file(config_dir, "portal.zon", portal) != 0) {
		fprintf(stderr, "BLUFF-WM: failed to create default configuration files in %s: %s\n",
			config_dir, strerror(errno));
		return -1;
	}
	return 0;
}

static void reapply_layout(void);
static void focus_toplevel(struct toplevel *t);

static void spawn_command(const char *command) {
	if (!command || !command[0]) return;
	pid_t pid = fork();
	if (pid == 0) {
		execl("/bin/sh", "sh", "-c", command, (char *)NULL);
		_exit(127);
	}
	if (pid < 0) fprintf(stderr, "BLUFF-WM: could not launch command: %s\n", strerror(errno));
}

static struct toplevel *focused_toplevel(void) {
	if (!g_server || !g_server->seat) return NULL;
	struct wlr_surface *surface = g_server->seat->keyboard_state.focused_surface;
	if (!surface) return NULL;
	struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(surface);
	if (!xdg || xdg->role != WLR_XDG_SURFACE_ROLE_TOPLEVEL) return NULL;
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (t->xdg->base == xdg) return t;
	}
	return NULL;
}

static struct wlr_output *first_output(void) {
	if (!g_server) return NULL;
	struct wlr_output_layout_output *layout_output;
	wl_list_for_each(layout_output, &g_server->output_layout->outputs, link) {
		return layout_output->output;
	}
	return NULL;
}

static struct toplevel *toplevel_at_surface(struct wlr_surface *surface) {
	struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(surface);
	if (!xdg) return NULL;
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (t->xdg->base == xdg) return t;
	}
	return NULL;
}

static void update_pointer_focus(uint32_t time_msec) {
	double sx, sy;
	struct wlr_scene_node *node = wlr_scene_node_at(&g_server->scene->tree.node,
		g_server->cursor->x, g_server->cursor->y, &sx, &sy);
	struct wlr_surface *surface = NULL;
	if (node && node->type == WLR_SCENE_NODE_BUFFER) {
		struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
		struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
		if (scene_surface) surface = scene_surface->surface;
	}
	if (surface) {
		wlr_seat_pointer_notify_enter(g_server->seat, surface, sx, sy);
		struct toplevel *t = toplevel_at_surface(surface);
		if (t && t->mapped && t->workspace == g_server->active_workspace)
			focus_toplevel(t);
	} else {
		wlr_seat_pointer_notify_clear_focus(g_server->seat);
	}
	(void)time_msec;
}

static void reapply_layout(void) {
	if (!g_server) return;
	struct wlr_output_layout_output *lo;
	wl_list_for_each(lo, &g_server->output_layout->outputs, link) {
		struct wlr_output *output = lo->output;
		int ox, oy, ow, oh;
		wlr_output_effective_resolution(output, &ow, &oh);
		struct wlr_box box;
		wlr_output_layout_get_box(g_server->output_layout, output, &box);
		ox = box.x;
		oy = box.y;
		int visible_count = 0;
		struct toplevel *t;
		wl_list_for_each(t, &g_server->toplevels, link) {
			if (t->mapped && t->workspace == g_server->active_workspace) visible_count++;
		}
		if (visible_count == 0) continue;
		int gap = 8;
		int tile_width = ow;
		if (visible_count > 1) tile_width = (ow - gap * (visible_count + 1)) / visible_count;
		if (tile_width < 320) tile_width = 320;
		int index = 0;
		wl_list_for_each(t, &g_server->toplevels, link) {
			if (!t->mapped || t->workspace != g_server->active_workspace) {
				if (t->scene) wlr_scene_node_set_enabled(&t->scene->node, false);
				continue;
			}
			wlr_scene_node_set_enabled(&t->scene->node, true);
			int x = ox + gap + index * (tile_width + gap);
			int y = oy + gap;
			int width = tile_width;
			int height = oh - gap * 2;
			wlr_scene_node_set_position(&t->scene->node, x, y);
			wlr_xdg_toplevel_set_tiled(t->xdg, WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
			wlr_xdg_toplevel_set_size(t->xdg, width, height);
			index++;
		}
		break;
	}
}

static void focus_toplevel(struct toplevel *t) {
	if (!g_server || !g_server->seat) return;
	struct toplevel *candidate;
	wl_list_for_each(candidate, &g_server->toplevels, link) {
		if (candidate->xdg) wlr_xdg_toplevel_set_activated(candidate->xdg, false);
	}
	if (t) {
		g_server->active_workspace = t->workspace;
		reapply_layout();
		wlr_xdg_toplevel_set_activated(t->xdg, true);
		wlr_seat_keyboard_notify_enter(g_server->seat, t->xdg->base->surface,
			g_server->keyboard ? g_server->keyboard->keycodes : NULL,
			g_server->keyboard ? g_server->keyboard->num_keycodes : 0,
			g_server->keyboard ? &g_server->keyboard->modifiers : NULL);
		wlr_scene_node_raise_to_top(&t->scene->node);
	}
}

static void toplevel_map(struct wl_listener *listener, void *data) {
	struct toplevel *t = wl_container_of(listener, t, map);
	if (t->mapped) return;
	t->mapped = true;
	t->workspace = g_server->active_workspace;
	wl_list_insert(&g_server->toplevels, &t->link);
	reapply_layout();
	focus_toplevel(t);
}

static void toplevel_unmap(struct wl_listener *listener, void *data) {
	struct toplevel *t = wl_container_of(listener, t, unmap);
	t->mapped = false;
	wlr_scene_node_set_enabled(&t->scene->node, false);
	reapply_layout();
}

static void toplevel_destroy(struct wl_listener *listener, void *data) {
	struct toplevel *t = wl_container_of(listener, t, destroy);
	wl_list_remove(&t->link);
	free(t);
	reapply_layout();
}

static void toplevel_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct toplevel *t = wl_container_of(listener, t, commit);
	if (!t->mapped) return;
	reapply_layout();
}

static void handle_new_xdg_surface(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_xdg_surface *xdg = data;
	if (xdg->role != WLR_XDG_SURFACE_ROLE_TOPLEVEL) return;
	struct toplevel *t = calloc(1, sizeof(*t));
	if (!t) return;
	t->server = g_server;
	t->xdg = xdg->toplevel;
	t->scene = wlr_scene_xdg_surface_create(&g_server->scene->tree, xdg);
	t->workspace = g_server->active_workspace;
	wl_list_init(&t->link);
	t->map.notify = toplevel_map;
	wl_signal_add(&xdg->surface->events.map, &t->map);
	t->unmap.notify = toplevel_unmap;
	wl_signal_add(&xdg->surface->events.unmap, &t->unmap);
	t->destroy.notify = toplevel_destroy;
	wl_signal_add(&xdg->surface->events.destroy, &t->destroy);
	t->commit.notify = toplevel_commit;
	wl_signal_add(&xdg->surface->events.commit, &t->commit);
	wlr_xdg_toplevel_set_tiled(t->xdg, WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
	wlr_xdg_surface_schedule_configure(xdg);
}

static void output_frame(struct wl_listener *listener, void *data) {
	struct wlr_output *output = data;
	struct wlr_scene_output *scene_output = wlr_scene_get_scene_output(g_server->scene, output);
	if (!scene_output) return;
	if (wlr_scene_output_commit(scene_output, NULL)) {
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		wlr_scene_output_send_frame_done(scene_output, &now);
	}
	wlr_output_schedule_frame(output);
}

static void handle_new_output(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_output *output = data;
	if (!wlr_output_init_render(output, g_server->allocator, g_server->renderer)) {
		fprintf(stderr, "BLUFF-WM: failed to initialize renderer for output %s\n", output->name);
		return;
	}
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, true);
	struct wlr_output_mode *mode = wlr_output_preferred_mode(output);
	if (mode) wlr_output_state_set_mode(&state, mode);
	else wlr_output_state_set_custom_mode(&state, 1920, 1080, 60000);
	wlr_output_commit_state(output, &state);
	wlr_output_state_finish(&state);
	wlr_output_layout_add_auto(g_server->output_layout, output);
	struct wlr_scene_output *scene_output = wlr_scene_output_create(g_server->scene, output);
	struct wlr_output_layout_output *lo = wlr_output_layout_get(g_server->output_layout, output);
	wlr_scene_output_layout_add_output(g_server->scene_layout, lo, scene_output);
	wlr_xcursor_manager_load(g_server->cursor_manager, output->scale);
	wlr_cursor_set_xcursor(g_server->cursor, g_server->cursor_manager, "default");
	struct wl_listener *frame = calloc(1, sizeof(*frame));
	if (frame) {
		frame->notify = output_frame;
		wl_signal_add(&output->events.frame, frame);
	}
	reapply_layout();
}

static void keyboard_key(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_keyboard *keyboard = g_server->keyboard;
	struct wlr_keyboard_key_event *event = data;
	const xkb_keysym_t *syms = NULL;
	size_t n = 0;
	struct toplevel *focused = focused_toplevel();
	bool handled = false;
	n = xkb_state_key_get_syms(keyboard->xkb_state, event->keycode + 8, &syms);
	uint32_t mods = keyboard->modifiers.depressed;
	const char *mod_name = getenv("BLUFF_MOD_KEY");
	uint32_t mod_mask = WLR_MODIFIER_LOGO;
	if (mod_name && strcasecmp(mod_name, "Alt") == 0) mod_mask = WLR_MODIFIER_ALT;
	else if (mod_name && (strcasecmp(mod_name, "Ctrl") == 0 || strcasecmp(mod_name, "Control") == 0))
		mod_mask = WLR_MODIFIER_CTRL;
	bool mod_pressed = mods & mod_mask;
	if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED && n > 0) {
		xkb_keysym_t sym = syms[0];
		bool action_key = sym == XKB_KEY_t || sym == XKB_KEY_Return ||
			sym == XKB_KEY_b || sym == XKB_KEY_e || sym == XKB_KEY_f ||
			sym == XKB_KEY_space || sym == XKB_KEY_q || sym == XKB_KEY_Left ||
			sym == XKB_KEY_Right || sym == XKB_KEY_Tab ||
			(sym >= XKB_KEY_1 && sym <= XKB_KEY_9);
		if (mod_pressed && action_key) handled = true;
		if ((mods & WLR_MODIFIER_CTRL) && (mods & WLR_MODIFIER_ALT) &&
			sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12 && g_server->session)
			handled = true;
	}
	if (event->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		bool ctrl_alt = (mods & WLR_MODIFIER_CTRL) && (mods & WLR_MODIFIER_ALT);
		bool shift = mods & (WLR_MODIFIER_SHIFT);
		if (ctrl_alt && n > 0 && syms[0] >= XKB_KEY_F1 && syms[0] <= XKB_KEY_F12) {
			unsigned vt = (unsigned)(syms[0] - XKB_KEY_F1) + 1;
			if (g_server->session && wlr_session_change_vt(g_server->session, vt))
				handled = true;
		}
		if (!handled && mod_pressed && n > 0) {
			xkb_keysym_t sym = syms[0];
			if (sym == XKB_KEY_t || sym == XKB_KEY_Return) {
				const char *command = getenv("BLUFF_TERMINAL");
				if (command) spawn_command(command);
				handled = true;
			} else if (sym == XKB_KEY_b) {
				const char *command = getenv("BLUFF_BROWSER");
				if (command) spawn_command(command);
				handled = true;
			} else if (sym == XKB_KEY_e || sym == XKB_KEY_f) {
				const char *command = sym == XKB_KEY_e && shift ?
					getenv("BLUFF_EDITOR") : getenv("BLUFF_FILE_MANAGER");
				if (command) spawn_command(command);
				handled = true;
			} else if (sym == XKB_KEY_space) {
				const char *command = getenv("BLUFF_LAUNCHER");
				if (command) spawn_command(command);
				handled = true;
			} else if (sym == XKB_KEY_q) {
				if (shift) wl_display_terminate(g_server->display);
				else if (focused) wlr_xdg_toplevel_send_close(focused->xdg);
				handled = true;
			} else if (sym == XKB_KEY_Left) {
				if (focused) {
					if (shift && focused->link.prev != &g_server->toplevels) {
						struct wl_list *previous = focused->link.prev;
						wl_list_remove(&focused->link);
						wl_list_insert(previous->prev, &focused->link);
						reapply_layout();
					} else if (!shift && focused->link.prev != &g_server->toplevels) {
						struct toplevel *next;
						next = wl_container_of(focused->link.prev, next, link);
						focus_toplevel(next);
					}
				}
				handled = true;
			} else if (sym == XKB_KEY_Right) {
				if (focused) {
					if (shift && focused->link.next != &g_server->toplevels) {
						struct wl_list *next = focused->link.next;
						wl_list_remove(&focused->link);
						wl_list_insert(next, &focused->link);
						reapply_layout();
					} else if (!shift && focused->link.next != &g_server->toplevels) {
						struct toplevel *next;
						next = wl_container_of(focused->link.next, next, link);
						focus_toplevel(next);
					}
				}
				handled = true;
			} else if (sym == XKB_KEY_Tab) {
				struct toplevel *candidate;
				if (focused && focused->link.next != &g_server->toplevels) {
					candidate = wl_container_of(focused->link.next, candidate, link);
					if (candidate->mapped && candidate->workspace == g_server->active_workspace)
						focus_toplevel(candidate);
				} else if (g_server->toplevels.next != &g_server->toplevels) {
					candidate = wl_container_of(g_server->toplevels.next, candidate, link);
					if (candidate->mapped && candidate->workspace == g_server->active_workspace)
						focus_toplevel(candidate);
				}
				handled = true;
			} else if (sym >= XKB_KEY_1 && sym <= XKB_KEY_9) {
				g_server->active_workspace = (int)(sym - XKB_KEY_1);
				reapply_layout();
				handled = true;
			} else if (sym == XKB_KEY_F11) {
				handled = true;
			}
		}
	}
	if (!handled) wlr_seat_keyboard_notify_key(g_server->seat, event->time_msec,
		event->keycode, event->state);
}

static void keyboard_modifiers(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_keyboard *keyboard = g_server->keyboard;
	(void)data;
	wlr_seat_set_keyboard(g_server->seat, keyboard);
	wlr_seat_keyboard_notify_modifiers(g_server->seat, &keyboard->modifiers);
}

static void cursor_motion(struct wl_listener *listener, void *data) {
	struct wlr_pointer_motion_event *event = data;
	wlr_cursor_move(g_server->cursor, &event->pointer->base, event->delta_x, event->delta_y);
	update_pointer_focus(event->time_msec);
	wlr_seat_pointer_notify_motion(g_server->seat, event->time_msec,
		g_server->seat->pointer_state.sx, g_server->seat->pointer_state.sy);
}

static void cursor_motion_absolute(struct wl_listener *listener, void *data) {
	struct wlr_pointer_motion_absolute_event *event = data;
	wlr_cursor_warp_absolute(g_server->cursor, &event->pointer->base,
		event->x, event->y);
	update_pointer_focus(event->time_msec);
	wlr_seat_pointer_notify_motion(g_server->seat, event->time_msec,
		g_server->seat->pointer_state.sx, g_server->seat->pointer_state.sy);
}

static void cursor_button(struct wl_listener *listener, void *data) {
	struct wlr_pointer_button_event *event = data;
	wlr_seat_pointer_notify_button(g_server->seat, event->time_msec,
		event->button, event->state);
}

static void cursor_axis(struct wl_listener *listener, void *data) {
	struct wlr_pointer_axis_event *event = data;
	wlr_seat_pointer_notify_axis(g_server->seat, event->time_msec,
		event->orientation, event->delta, event->delta_discrete, event->source
#if BLUFF_WLROOTS_020
		, WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL
#endif
		);
}

static void cursor_frame(struct wl_listener *listener, void *data) {
	(void)listener;
	(void)data;
	wlr_seat_pointer_notify_frame(g_server->seat);
}

static void seat_request_cursor(struct wl_listener *listener, void *data) {
	struct wlr_seat_pointer_request_set_cursor_event *event = data;
	if (event->seat_client == g_server->seat->pointer_state.focused_client) {
		wlr_cursor_set_surface(g_server->cursor, event->surface,
			event->hotspot_x, event->hotspot_y);
	}
}

static void handle_new_input(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_input_device *device = data;
	uint32_t capabilities = 0;
	if (device->type == WLR_INPUT_DEVICE_KEYBOARD) {
		struct wlr_keyboard *keyboard = wlr_keyboard_from_input_device(device);
		struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		struct xkb_keymap *keymap = xkb_keymap_new_from_names(context, NULL,
			XKB_KEYMAP_COMPILE_NO_FLAGS);
		wlr_keyboard_set_keymap(keyboard, keymap);
		wlr_keyboard_set_repeat_info(keyboard, 25, 600);
		xkb_keymap_unref(keymap);
		xkb_context_unref(context);
		g_server->keyboard = keyboard;
		wlr_seat_set_keyboard(g_server->seat, keyboard);
		struct wl_listener *key_listener = calloc(1, sizeof(*key_listener));
		struct wl_listener *mod_listener = calloc(1, sizeof(*mod_listener));
		if (key_listener) {
			key_listener->notify = keyboard_key;
			wl_signal_add(&keyboard->events.key, key_listener);
		}
		if (mod_listener) {
			mod_listener->notify = keyboard_modifiers;
			wl_signal_add(&keyboard->events.modifiers, mod_listener);
		}
		capabilities |= WL_SEAT_CAPABILITY_KEYBOARD;
	}
	if (device->type == WLR_INPUT_DEVICE_POINTER) {
		wlr_cursor_attach_input_device(g_server->cursor, device);
		struct wlr_pointer *pointer = wlr_pointer_from_input_device(device);
		struct wl_listener *motion = calloc(1, sizeof(*motion));
		struct wl_listener *absolute = calloc(1, sizeof(*absolute));
		struct wl_listener *button = calloc(1, sizeof(*button));
		struct wl_listener *axis = calloc(1, sizeof(*axis));
		struct wl_listener *frame = calloc(1, sizeof(*frame));
		if (motion) { motion->notify = cursor_motion; wl_signal_add(&pointer->events.motion, motion); }
		if (absolute) { absolute->notify = cursor_motion_absolute; wl_signal_add(&pointer->events.motion_absolute, absolute); }
		if (button) { button->notify = cursor_button; wl_signal_add(&pointer->events.button, button); }
		if (axis) { axis->notify = cursor_axis; wl_signal_add(&pointer->events.axis, axis); }
		if (frame) { frame->notify = cursor_frame; wl_signal_add(&pointer->events.frame, frame); }
		capabilities |= WL_SEAT_CAPABILITY_POINTER;
	}
	wlr_seat_set_capabilities(g_server->seat, capabilities);
}

#if BLUFF_FEATURE_XWAYLAND
struct xwayland_view {
	struct wlr_xwayland_surface *surface;
	struct wlr_scene_surface *scene;
	struct wl_listener associate;
	struct wl_listener dissociate;
	struct wl_listener destroy;
};

static void xwayland_associate(struct wl_listener *listener, void *data) {
	struct xwayland_view *view = wl_container_of(listener, view, associate);
	(void)data;
	view->scene = wlr_scene_surface_create(&g_server->scene->tree,
		view->surface->surface);
	if (!view->scene) return;
	wlr_scene_node_set_position(&view->scene->buffer->node, view->surface->x, view->surface->y);
	wlr_xwayland_surface_activate(view->surface, true);
	wlr_seat_keyboard_notify_enter(g_server->seat, view->surface->surface,
		g_server->keyboard ? g_server->keyboard->keycodes : NULL,
		g_server->keyboard ? g_server->keyboard->num_keycodes : 0,
		g_server->keyboard ? &g_server->keyboard->modifiers : NULL);
}

static void xwayland_dissociate(struct wl_listener *listener, void *data) {
	struct xwayland_view *view = wl_container_of(listener, view, dissociate);
	(void)data;
	if (view->scene) wlr_scene_node_destroy(&view->scene->buffer->node);
	view->scene = NULL;
}

static void xwayland_destroy(struct wl_listener *listener, void *data) {
	struct xwayland_view *view = wl_container_of(listener, view, destroy);
	(void)data;
	free(view);
}

static void xwayland_new_surface(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_xwayland_surface *surface = data;
	struct xwayland_view *view = calloc(1, sizeof(*view));
	if (!view) return;
	view->surface = surface;
	view->associate.notify = xwayland_associate;
	wl_signal_add(&surface->events.associate, &view->associate);
	view->dissociate.notify = xwayland_dissociate;
	wl_signal_add(&surface->events.dissociate, &view->dissociate);
	view->destroy.notify = xwayland_destroy;
	wl_signal_add(&surface->events.destroy, &view->destroy);
}
#endif

int bluff_compositor_run(void) {
	signal(SIGCHLD, SIG_IGN);
	g_server = calloc(1, sizeof(*g_server));
	if (!g_server) return 1;
	g_server->display = wl_display_create();
	if (!g_server->display) { free(g_server); g_server = NULL; return 2; }
	g_server->active_workspace = 0;
	wl_list_init(&g_server->toplevels);

	struct wlr_session *session = NULL;
	g_server->backend = wlr_backend_autocreate(
#if BLUFF_WLROOTS_020
		wl_display_get_event_loop(g_server->display),
#else
		g_server->display,
#endif
		&session);
	g_server->session = session;
	if (!g_server->backend) {
		wl_display_destroy(g_server->display);
		free(g_server);
		g_server = NULL;
		return 3;
	}
	g_server->renderer = wlr_renderer_autocreate(g_server->backend);
	if (!g_server->renderer) return 4;
	wlr_renderer_init_wl_display(g_server->renderer, g_server->display);
	g_server->allocator = wlr_allocator_autocreate(g_server->backend, g_server->renderer);
	g_server->compositor = wlr_compositor_create(g_server->display, 6, g_server->renderer);
	g_server->scene = wlr_scene_create();
	g_server->output_layout = wlr_output_layout_create(
#if BLUFF_WLROOTS_020
		g_server->display
#endif
	);
	g_server->scene_layout = wlr_scene_attach_output_layout(g_server->scene, g_server->output_layout);
	g_server->seat = wlr_seat_create(g_server->display, "seat0");
	g_server->cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(g_server->cursor, g_server->output_layout);
	g_server->cursor_manager = wlr_xcursor_manager_create(NULL, 24);
	wlr_xcursor_manager_load(g_server->cursor_manager, 1);

	g_server->xdg_shell = wlr_xdg_shell_create(g_server->display, 6);
	g_server->new_output.notify = handle_new_output;
	wl_signal_add(&g_server->backend->events.new_output, &g_server->new_output);
	g_server->new_xdg_surface.notify = handle_new_xdg_surface;
	wl_signal_add(&g_server->xdg_shell->events.new_surface, &g_server->new_xdg_surface);
	g_server->new_input.notify = handle_new_input;
	wl_signal_add(&g_server->backend->events.new_input, &g_server->new_input);
	g_server->cursor_motion.notify = cursor_motion;
	wl_signal_add(&g_server->cursor->events.motion, &g_server->cursor_motion);
	g_server->cursor_motion_absolute.notify = cursor_motion_absolute;
	wl_signal_add(&g_server->cursor->events.motion_absolute, &g_server->cursor_motion_absolute);
	g_server->cursor_button.notify = cursor_button;
	wl_signal_add(&g_server->cursor->events.button, &g_server->cursor_button);
	g_server->cursor_axis.notify = cursor_axis;
	wl_signal_add(&g_server->cursor->events.axis, &g_server->cursor_axis);
	g_server->cursor_frame.notify = cursor_frame;
	wl_signal_add(&g_server->cursor->events.frame, &g_server->cursor_frame);
	g_server->request_cursor.notify = seat_request_cursor;
	wl_signal_add(&g_server->seat->events.request_set_cursor, &g_server->request_cursor);

#if BLUFF_FEATURE_XWAYLAND
	if (access("/usr/bin/Xwayland", X_OK) == 0) {
		g_server->xwayland = wlr_xwayland_create(g_server->display,
			g_server->compositor, true);
		if (g_server->xwayland) {
			wlr_xwayland_set_seat(g_server->xwayland, g_server->seat);
			g_server->new_xwayland_surface.notify = xwayland_new_surface;
			wl_signal_add(&g_server->xwayland->events.new_surface,
				&g_server->new_xwayland_surface);
		}
	}
#endif

	const char *socket = wl_display_add_socket_auto(g_server->display);
	if (!socket) return 5;
	setenv("WAYLAND_DISPLAY", socket, 1);
	fprintf(stderr, "BLUFF-WM: WAYLAND_DISPLAY=%s\n", socket);
	if (!wlr_backend_start(g_server->backend)) return 6;
	wl_display_run(g_server->display);
	wl_display_destroy_clients(g_server->display);
	wl_display_destroy(g_server->display);
#if BLUFF_FEATURE_XWAYLAND
	if (g_server->xwayland) wlr_xwayland_destroy(g_server->xwayland);
#endif
	wlr_cursor_destroy(g_server->cursor);
	wlr_xcursor_manager_destroy(g_server->cursor_manager);
	free(g_server);
	g_server = NULL;
	return 0;
}
