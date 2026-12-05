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
#include <sys/wait.h>
#include <sys/stat.h>
#include <drm_fourcc.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include <xkbcommon/xkbcommon.h>
#include <wayland-server-core.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/backend.h>
#include <wlr/backend/session.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_shell.h>
#if BLUFF_FEATURE_XWAYLAND
#include <wlr/xwayland/xwayland.h>
#endif

struct launched_child {
	pid_t pid;
	pid_t process_group;
	char action[32];
	char command[256];
};

struct input_listener_bundle {
	struct wl_listener device_destroy;
	struct wl_listener *listeners[7];
	size_t listener_count;
};

struct output_frame_listener {
	struct wlr_output *output;
	struct wl_listener frame;
	struct wl_listener destroy;
};

struct server {
	struct wl_display *display;
	struct wlr_backend *backend;
	struct wlr_session *session;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_compositor *compositor;
	struct wlr_scene *scene;
	struct wlr_scene_tree *ui_scene;
	struct wlr_scene_tree *background_layer;
	struct wlr_scene_tree *bottom_layer;
	struct wlr_scene_tree *window_layer;
	struct wlr_scene_tree *top_layer;
	struct wlr_scene_tree *overlay_layer;
	struct wlr_output_layout *output_layout;
	struct wlr_scene_output_layout *scene_layout;
	struct wlr_seat *seat;
	struct launched_child children[128];
	size_t child_process_group_count;
	char wayland_socket[128];
	char private_dbus_address[512];
	pid_t private_dbus_pid;
	struct wlr_cursor *cursor;
	struct wlr_xcursor_manager *cursor_manager;
	struct wlr_xdg_shell *xdg_shell;
	struct wlr_layer_shell_v1 *layer_shell;
#if BLUFF_FEATURE_XWAYLAND
	struct wlr_xwayland *xwayland;
	struct wl_listener xwayland_ready;
	struct wl_listener new_xwayland_surface;
#endif
	struct wl_list toplevels;
	struct wl_listener new_output;
	struct wl_listener new_xdg_surface;
	struct wl_listener new_layer_surface;
	struct wl_listener new_input;
	struct wl_listener cursor_motion;
	struct wl_listener cursor_motion_absolute;
	struct wl_listener cursor_button;
	struct wl_listener cursor_axis;
	struct wl_listener cursor_frame;
	struct wl_listener request_cursor;
	struct wlr_keyboard *keyboard;
	uint32_t seat_capabilities;
	int active_workspace;
	int outer_gap;
	int inner_gap;
	bool focus_follows_pointer;
	bool overview_active;
	bool cheatsheet_active;
	size_t overview_selection;
	uint32_t swallowed_keycodes[WLR_KEYBOARD_KEYS_CAP];
	size_t swallowed_keycode_count;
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
	int resize_width;
	int resize_height;
	char title[160];
};

struct pending_toplevel {
	struct wlr_xdg_surface *xdg;
	struct wl_event_source *configure_idle;
	struct wl_listener commit;
	struct wl_listener destroy;
};

struct keyboard_listener {
	struct wl_listener listener;
	struct wlr_keyboard *keyboard;
};

struct layer_surface_listener {
	struct wlr_layer_surface_v1 *layer_surface;
	struct wlr_scene_layer_surface_v1 *scene_layer;
	struct wl_event_source *configure_idle;
	struct wl_listener commit;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener destroy;
	bool configured;
};

static struct server *g_server;
static FT_Library ui_font_library;
static FT_Face ui_font_face;

static int terminate_on_signal(int signal_number, void *data) {
	struct server *server = data;
	(void)signal_number;
	wl_display_terminate(server->display);
	return 0;
}

static void terminate_child_process_groups(struct server *server) {
	for (size_t i = 0; i < server->child_process_group_count; i++)
		(void)kill(-server->children[i].process_group, SIGTERM);
	for (unsigned attempt = 0; attempt < 100; attempt++) {
		bool running = false;
		for (size_t i = 0; i < server->child_process_group_count;) {
			int status;
			pid_t result = waitpid(server->children[i].pid, &status, WNOHANG);
			if (result == 0) {
				running = true;
				i++;
			} else if (result > 0 || (result < 0 && errno == ECHILD)) {
				server->child_process_group_count--;
				server->children[i] = server->children[server->child_process_group_count];
			} else i++;
		}
		if (!running) break;
		(void)poll(NULL, 0, 10);
	}
	for (size_t i = 0; i < server->child_process_group_count; i++) {
		(void)kill(-server->children[i].process_group, SIGKILL);
		(void)waitpid(server->children[i].pid, NULL, 0);
	}
	server->child_process_group_count = 0;
	if (server->private_dbus_pid > 0) {
		(void)kill(server->private_dbus_pid, SIGTERM);
		bool exited = false;
		for (unsigned attempt = 0; attempt < 50; attempt++) {
			pid_t result = waitpid(server->private_dbus_pid, NULL, WNOHANG);
			if (result == server->private_dbus_pid ||
					(result < 0 && errno == ECHILD)) {
				exited = true;
				break;
			}
			(void)poll(NULL, 0, 10);
		}
		if (!exited) {
			(void)kill(server->private_dbus_pid, SIGKILL);
			while (waitpid(server->private_dbus_pid, NULL, 0) < 0 && errno == EINTR) {}
		}
		server->private_dbus_pid = 0;
	}
}

static bool start_private_dbus_session(struct server *server) {
	int pipe_fds[2];
	if (pipe(pipe_fds) != 0) return false;
	pid_t pid = fork();
	if (pid < 0) {
		close(pipe_fds[0]);
		close(pipe_fds[1]);
		return false;
	}
	if (pid == 0) {
		close(pipe_fds[0]);
		if (dup2(pipe_fds[1], STDOUT_FILENO) < 0) _exit(126);
		close(pipe_fds[1]);
		execlp("dbus-daemon", "dbus-daemon", "--session", "--nofork",
			"--print-address=1", (char *)NULL);
		_exit(127);
	}
	close(pipe_fds[1]);
	size_t length = 0;
	while (length + 1 < sizeof(server->private_dbus_address)) {
		char character;
		ssize_t count = read(pipe_fds[0], &character, 1);
		if (count <= 0) break;
		if (character == '\n') break;
		server->private_dbus_address[length++] = character;
	}
	close(pipe_fds[0]);
	server->private_dbus_address[length] = '\0';
	if (length == 0 || length + 1 >= sizeof(server->private_dbus_address)) {
		(void)kill(pid, SIGTERM);
		(void)waitpid(pid, NULL, 0);
		return false;
	}
	server->private_dbus_pid = pid;
	fprintf(stderr, "BLUFF-WM: nested D-Bus session started\n");
	return true;
}

static int reap_children_on_signal(int signal_number, void *data) {
	struct server *server = data;
	(void)signal_number;
	int status;
	pid_t pid;
	while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
		for (size_t i = 0; i < server->child_process_group_count; i++) {
			struct launched_child *child = &server->children[i];
			if (child->pid != pid) continue;
			if (WIFEXITED(status)) {
				int code = WEXITSTATUS(status);
				if (code == 0)
					fprintf(stderr, "BLUFF-WM: action '%s' command '%s' exited successfully\n",
						child->action, child->command);
				else
					fprintf(stderr, "BLUFF-WM: action '%s' command '%s' failed with exit code %d\n",
						child->action, child->command, code);
			} else if (WIFSIGNALED(status)) {
				fprintf(stderr, "BLUFF-WM: action '%s' command '%s' terminated by signal %d%s\n",
					child->action, child->command, WTERMSIG(status),
					WCOREDUMP(status) ? " (core dumped)" : "");
			}
			server->child_process_group_count--;
			server->children[i] = server->children[server->child_process_group_count];
			break;
		}
	}
	return 0;
}

static int ensure_directory(const char *path) {
	if (mkdir(path, 0700) == 0 || errno == EEXIST) return 0;
	return -1;
}

static int configured_gap(const char *name) {
	const char *value = getenv(name);
	if (!value || !value[0]) return 8;
	char *end = NULL;
	errno = 0;
	long parsed = strtol(value, &end, 10);
	if (errno != 0 || end == value || *end != '\0') return 8;
	if (parsed < 0) return 0;
	if (parsed > 128) return 128;
	return (int)parsed;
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
		"    .show_cheatsheet_on_startup = true,\n"
		"    .autostart = .{},\n"
		"    .binds = .{\n"
		"        .overview = \"MOD+O\",\n"
		"        .cheatsheet = \"MOD+F1\",\n"
		"        .terminal = \"MOD+T\",\n"
		"        .terminal_return = \"MOD+Return\",\n"
		"        .file_manager = \"MOD+E\",\n"
		"        .file_manager_alt = \"MOD+F\",\n"
		"        .browser = \"MOD+B\",\n"
		"        .launcher = \"MOD+Space\",\n"
		"        .editor = \"MOD+Shift+E\",\n"
		"        .close_window = \"MOD+Q\",\n"
		"        .quit = \"MOD+Shift+Q\",\n"
		"        .focus_left = \"MOD+Left\",\n"
		"        .focus_right = \"MOD+Right\",\n"
		"        .move_left = \"MOD+Shift+Left\",\n"
		"        .move_right = \"MOD+Shift+Right\",\n"
		"        .focus_next = \"MOD+Tab\",\n"
		"        .resize_width_increase = \"MOD+Equals\",\n"
		"        .resize_width_decrease = \"MOD+Minus\",\n"
		"        .resize_height_increase = \"MOD+Shift+Equals\",\n"
		"        .resize_height_decrease = \"MOD+Shift+Minus\",\n"
		"        .workspace_1 = \"MOD+1\",\n"
		"        .workspace_2 = \"MOD+2\",\n"
		"        .workspace_3 = \"MOD+3\",\n"
		"        .workspace_4 = \"MOD+4\",\n"
		"        .workspace_5 = \"MOD+5\",\n"
		"        .workspace_6 = \"MOD+6\",\n"
		"        .workspace_7 = \"MOD+7\",\n"
		"        .workspace_8 = \"MOD+8\",\n"
		"        .workspace_9 = \"MOD+9\",\n"
		"    },\n"
		"}\n";
	static const char apps[] =
		".{\n"
		"    .file_manager = \"thunar\",\n"
		"    .browser = \"firefox\",\n"
		"    .terminal = \"alacritty\",\n"
		"    .editor = \"mousepad\",\n"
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

static void log_binding_match(const char *action, const char *binding_name,
		const char *alternate_binding_name) {
	const char *binding = binding_name ? getenv(binding_name) : NULL;
	const char *alternate = alternate_binding_name ?
		getenv(alternate_binding_name) : NULL;
	fprintf(stderr, "BLUFF-WM: keybind action='%s' binding='%s'%s%s%s matched\n",
		action, binding ? binding : "UNBOUND",
		alternate ? " alternate='" : "",
		alternate ? alternate : "", alternate ? "'" : "");
}

static void spawn_command(const char *action, const char *command) {
	if (!command || !command[0]) {
		fprintf(stderr, "BLUFF-WM: cannot launch an empty command\n");
		return;
	}
	char isolated_browser_command[4096];
	const char *editor_fallback_command = "mousepad";
	char isolated_rofi_command[4096];
	const char *launch_command = command;
	bool nested_mode = getenv("BLUFF_NESTED_MODE") &&
		strcmp(getenv("BLUFF_NESTED_MODE"), "1") == 0;
	bool rofi_command = strncmp(command, "rofi", 4) == 0 &&
		(command[4] == '\0' || command[4] == ' ' || command[4] == '\t');
	bool firefox_command =
		(strncmp(command, "zen-browser", 11) == 0 &&
			(command[11] == '\0' || command[11] == ' ' || command[11] == '\t')) ||
		(strncmp(command, "firefox", 7) == 0 &&
			(command[7] == '\0' || command[7] == ' ' || command[7] == '\t'));
	if (nested_mode && strcmp(action, "browser") == 0 &&
			strncmp(command, "zen-browser", 11) == 0) {
		fprintf(stderr,
			"BLUFF-WM: Zen Browser is crashing in nested Wayland; falling back to Firefox\n");
		launch_command = "firefox --no-remote --new-instance";
		firefox_command = true;
	}
	if (nested_mode && strcmp(action, "editor") == 0 &&
			strncmp(command, "emacs", 5) == 0 &&
			(command[5] == '\0' || command[5] == ' ' || command[5] == '\t')) {
		fprintf(stderr,
			"BLUFF-WM: Emacs is not creating a nested Wayland window; using Mousepad for the editor keybind\n");
		launch_command = editor_fallback_command;
	}
	if (nested_mode && launch_command == command && firefox_command &&
			!strstr(command, "--no-remote") && !strstr(command, "--new-instance")) {
		int length = snprintf(isolated_browser_command,
			sizeof(isolated_browser_command), "%s --no-remote --new-instance", command);
		if (length < 0 || (size_t)length >= sizeof(isolated_browser_command)) {
			fprintf(stderr, "BLUFF-WM: browser command is too long to isolate\n");
			return;
		}
		launch_command = isolated_browser_command;
	}
	if (nested_mode && rofi_command && !strstr(command, "-pid")) {
		int length = snprintf(isolated_rofi_command, sizeof(isolated_rofi_command),
			"%s -pid \"$XDG_RUNTIME_DIR/bluff-wm-rofi-$$.pid\"", command);
		if (length < 0 || (size_t)length >= sizeof(isolated_rofi_command)) {
			fprintf(stderr, "BLUFF-WM: launcher command is too long to isolate\n");
			return;
		}
		launch_command = isolated_rofi_command;
	}
	fprintf(stderr, "BLUFF-WM: action '%s' launching '%s'%s\n", action,
		launch_command, nested_mode ? " [nested Wayland]" : "");
	pid_t pid = fork();
	if (pid == 0) {
		if (setpgid(0, 0) != 0)
			fprintf(stderr, "BLUFF-WM: could not isolate app process group: %s\n",
				strerror(errno));
		signal(SIGCHLD, SIG_DFL);
		if (nested_mode) {
			if (setenv("WAYLAND_DISPLAY", g_server->wayland_socket, 1) != 0 ||
					unsetenv("DISPLAY") != 0 ||
					unsetenv("ALACRITTY_SOCKET") != 0 ||
					unsetenv("DBUS_STARTER_ADDRESS") != 0 ||
					unsetenv("DBUS_STARTER_BUS_TYPE") != 0 ||
					(firefox_command ? unsetenv("GDK_BACKEND") :
						setenv("GDK_BACKEND", "wayland", 1)) != 0 ||
					setenv("WINIT_UNIX_BACKEND", "wayland", 1) != 0 ||
					setenv("MOZ_NO_REMOTE", "1", 1) != 0 ||
					setenv("MOZ_ENABLE_WAYLAND", "1", 1) != 0 ||
					setenv("XDG_SESSION_TYPE", "wayland", 1) != 0 ||
					setenv("QT_QPA_PLATFORM", "wayland", 1) != 0 ||
					setenv("SDL_VIDEODRIVER", "wayland", 1) != 0 ||
					setenv("ELECTRON_OZONE_PLATFORM_HINT", "wayland", 1) != 0) {
				fprintf(stderr, "BLUFF-WM: could not configure nested app environment: %s\n",
					strerror(errno));
				_exit(126);
			}
			if (g_server->private_dbus_address[0]) {
				if (setenv("DBUS_SESSION_BUS_ADDRESS",
						g_server->private_dbus_address, 1) != 0) {
					fprintf(stderr, "BLUFF-WM: could not isolate app D-Bus session: %s\n",
						strerror(errno));
					_exit(126);
				}
			} else if (unsetenv("DBUS_SESSION_BUS_ADDRESS") != 0) {
				fprintf(stderr, "BLUFF-WM: could not clear host D-Bus session: %s\n",
					strerror(errno));
				_exit(126);
			}
			if (getenv("BLUFF_DEBUG"))
				fprintf(stderr,
					"BLUFF-WM: child environment action='%s' WAYLAND_DISPLAY=%s DISPLAY=<unset> XDG_RUNTIME_DIR=%s\n",
					action, g_server->wayland_socket,
					getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "<unset>");
		}
		execl("/bin/sh", "sh", "-c", launch_command, (char *)NULL);
		_exit(127);
	}
	if (pid < 0) {
		fprintf(stderr, "BLUFF-WM: could not launch command: %s\n", strerror(errno));
	} else {
		(void)setpgid(pid, pid);
		if (g_server->child_process_group_count <
				sizeof(g_server->children) / sizeof(g_server->children[0])) {
			struct launched_child *child =
				&g_server->children[g_server->child_process_group_count++];
			child->pid = pid;
			child->process_group = pid;
			snprintf(child->action, sizeof(child->action), "%s", action);
			snprintf(child->command, sizeof(child->command), "%s", launch_command);
		} else {
			fprintf(stderr, "BLUFF-WM: app process tracking limit reached\n");
		}
	}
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
		if (t && t->mapped && t->workspace == g_server->active_workspace &&
			g_server->focus_follows_pointer && focused_toplevel() != t)
			focus_toplevel(t);
	} else {
		wlr_seat_pointer_notify_clear_focus(g_server->seat);
	}
	(void)time_msec;
}

struct ui_pixel_buffer {
	struct wlr_buffer base;
	uint32_t *pixels;
	size_t stride;
};

static void ui_buffer_destroy(struct wlr_buffer *base) {
	struct ui_pixel_buffer *buffer = wl_container_of(base, buffer, base);
	free(buffer->pixels);
	free(buffer);
}

static bool ui_buffer_begin_data_ptr_access(struct wlr_buffer *base, uint32_t flags,
		void **data, uint32_t *format, size_t *stride) {
	struct ui_pixel_buffer *buffer = wl_container_of(base, buffer, base);
	(void)flags;
	*data = buffer->pixels;
	*format = DRM_FORMAT_ARGB8888;
	*stride = buffer->stride;
	return true;
}

static void ui_buffer_end_data_ptr_access(struct wlr_buffer *base) {
	(void)base;
}

static const struct wlr_buffer_impl ui_buffer_impl = {
	.destroy = ui_buffer_destroy,
	.begin_data_ptr_access = ui_buffer_begin_data_ptr_access,
	.end_data_ptr_access = ui_buffer_end_data_ptr_access,
};

static struct ui_pixel_buffer *ui_buffer_create(int width, int height) {
	if (width <= 0 || height <= 0 || (size_t)width > SIZE_MAX / 4 / (size_t)height)
		return NULL;
	struct ui_pixel_buffer *buffer = calloc(1, sizeof(*buffer));
	if (!buffer) return NULL;
	buffer->stride = (size_t)width * 4;
	buffer->pixels = calloc((size_t)height, buffer->stride);
	if (!buffer->pixels) {
		free(buffer);
		return NULL;
	}
	wlr_buffer_init(&buffer->base, &ui_buffer_impl, width, height);
	return buffer;
}

static void ui_fill_rect(struct ui_pixel_buffer *buffer, int x, int y, int width,
		int height, uint32_t color) {
	if (!buffer || width <= 0 || height <= 0) return;
	int max_x = buffer->base.width;
	int max_y = buffer->base.height;
	int start_x = x < 0 ? 0 : x;
	int start_y = y < 0 ? 0 : y;
	int end_x = x + width > max_x ? max_x : x + width;
	int end_y = y + height > max_y ? max_y : y + height;
	uint32_t alpha = color >> 24;
	uint32_t red = ((color >> 16) & 0xFF) * alpha / 255;
	uint32_t green = ((color >> 8) & 0xFF) * alpha / 255;
	uint32_t blue = (color & 0xFF) * alpha / 255;
	uint32_t premultiplied = (alpha << 24) | (red << 16) | (green << 8) | blue;
	for (int py = start_y; py < end_y; py++) {
		for (int px = start_x; px < end_x; px++)
			buffer->pixels[(size_t)py * (size_t)buffer->base.width + (size_t)px] =
				premultiplied;
	}
}

static bool ui_init_font(void) {
	if (FT_Init_FreeType(&ui_font_library) != 0) return false;
	const char *font_path = getenv("BLUFF_FONT");
	if (font_path && font_path[0] &&
			FT_New_Face(ui_font_library, font_path, 0, &ui_font_face) == 0)
		return true;

	FcConfig *config = FcInitLoadConfigAndFonts();
	if (!config) return false;
	FcPattern *pattern = FcPatternCreate();
	if (!pattern) {
		FcConfigDestroy(config);
		return false;
	}
	FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)"sans-serif");
	FcPatternAddInteger(pattern, FC_WEIGHT, FC_WEIGHT_REGULAR);
	FcResult result;
	FcPattern *match = FcFontMatch(config, pattern, &result);
	FcPatternDestroy(pattern);
	FcConfigDestroy(config);
	if (!match) return false;
	FcChar8 *match_path = NULL;
	bool found = FcPatternGetString(match, FC_FILE, 0, &match_path) == FcResultMatch;
	int error = found ?
		FT_New_Face(ui_font_library, (const char *)match_path, 0, &ui_font_face) : 1;
	FcPatternDestroy(match);
	return error == 0;
}

static void ui_font_cleanup(void) {
	if (ui_font_face) {
		FT_Done_Face(ui_font_face);
		ui_font_face = NULL;
	}
	if (ui_font_library) {
		FT_Done_FreeType(ui_font_library);
		ui_font_library = NULL;
	}
}

static void display_binding(char *output, size_t output_size, const char *binding) {
	const char *mod_name = getenv("BLUFF_MOD_KEY");
	if (!mod_name || !mod_name[0]) mod_name = "Super";
	if (binding && (strncasecmp(binding, "MOD+", 4) == 0 ||
			strncasecmp(binding, "Super+", 6) == 0))
		snprintf(output, output_size, "%s%s", strcasecmp(mod_name, "Super") == 0 ?
			"MOD" : mod_name,
			binding + (strncasecmp(binding, "MOD+", 4) == 0 ? 3 : 5));
	else
		snprintf(output, output_size, "%s", binding ? binding : "UNBOUND");
}

static uint32_t ui_blend_pixel(uint32_t destination, uint32_t color,
		uint32_t coverage) {
	uint32_t alpha = ((color >> 24) * coverage + 127) / 255;
	uint32_t inverse = 255 - alpha;
	uint32_t red = ((((color >> 16) & 0xFF) * alpha + 127) / 255) +
		(((destination >> 16) & 0xFF) * inverse + 127) / 255;
	uint32_t green = ((((color >> 8) & 0xFF) * alpha + 127) / 255) +
		(((destination >> 8) & 0xFF) * inverse + 127) / 255;
	uint32_t blue = (((color & 0xFF) * alpha + 127) / 255) +
		((destination & 0xFF) * inverse + 127) / 255;
	uint32_t out_alpha = alpha + ((destination >> 24) * inverse + 127) / 255;
	if (red > 255) red = 255;
	if (green > 255) green = 255;
	if (blue > 255) blue = 255;
	if (out_alpha > 255) out_alpha = 255;
	return (out_alpha << 24) | (red << 16) | (green << 8) | blue;
}

static int ui_draw_text(struct ui_pixel_buffer *buffer, int x, int baseline,
		const char *text, unsigned size, uint32_t color) {
	if (!text || !ui_font_face || FT_Set_Pixel_Sizes(ui_font_face, 0, size) != 0)
		return x;
	for (const unsigned char *character = (const unsigned char *)text;
			*character; character++) {
		if (FT_Load_Char(ui_font_face, *character,
				FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0)
			continue;
		FT_GlyphSlot glyph = ui_font_face->glyph;
		FT_Bitmap *bitmap = &glyph->bitmap;
		int left = x + glyph->bitmap_left;
		int top = baseline - glyph->bitmap_top;
		for (unsigned row = 0; row < bitmap->rows; row++) {
			int py = top + (int)row;
			if (py < 0 || py >= buffer->base.height) continue;
			for (unsigned column = 0; column < bitmap->width; column++) {
				int px = left + (int)column;
				if (px < 0 || px >= buffer->base.width) continue;
				unsigned char coverage = bitmap->buffer[
					(size_t)row * (size_t)bitmap->pitch + column];
				if (!coverage) continue;
				size_t index = (size_t)py * (size_t)buffer->base.width + (size_t)px;
				buffer->pixels[index] = ui_blend_pixel(buffer->pixels[index],
					color, coverage);
			}
		}
		x += glyph->advance.x >> 6;
		if (x >= buffer->base.width) break;
	}
	return x;
}

static bool output_geometry(int *x, int *y, int *width, int *height) {
	struct wlr_output *output = first_output();
	if (!output) return false;
	struct wlr_box box;
	wlr_output_layout_get_box(g_server->output_layout, output, &box);
	wlr_output_effective_resolution(output, width, height);
	*x = box.x;
	*y = box.y;
	return *width > 0 && *height > 0;
}

static void overview_geometry(int index, int count, int outer_gap, int inner_gap,
		int width, int height, int *x, int *y, int *tile_width, int *tile_height) {
	int columns = 1;
	while (columns * columns < count) columns++;
	if (columns > 4) columns = 4;
	int rows = (count + columns - 1) / columns;
	int available_width = width - 2 * outer_gap - (columns - 1) * inner_gap;
	int available_height = height - 2 * outer_gap - (rows - 1) * inner_gap;
	*tile_width = available_width / columns;
	*tile_height = available_height / rows;
	if (*tile_width < 80) *tile_width = 80;
	if (*tile_height < 60) *tile_height = 60;
	int column = index % columns;
	int row = index / columns;
	*x = outer_gap + column * (*tile_width + inner_gap);
	*y = outer_gap + row * (*tile_height + inner_gap);
}

static void destroy_ui_scene(void) {
	if (!g_server->ui_scene) return;
	wlr_scene_node_destroy(&g_server->ui_scene->node);
	g_server->ui_scene = NULL;
}

static void draw_cheatsheet(struct ui_pixel_buffer *buffer) {
	int width = buffer->base.width;
	int height = buffer->base.height;
	ui_fill_rect(buffer, 0, 0, width, height, 0x8B080C14);
	int panel_width = width - 64 < 1120 ? width - 64 : 1120;
	int panel_height = height - 48 < 760 ? height - 48 : 760;
	if (panel_width < 440 || panel_height < 240) return;
	int left = (width - panel_width) / 2;
	int top = (height - panel_height) / 2;
	ui_fill_rect(buffer, left, top, panel_width, panel_height, 0xF0161D2A);
	ui_fill_rect(buffer, left, top, panel_width, 3, 0xFF60D4C1);
	ui_fill_rect(buffer, left + 26, top + 20, 38, 38, 0xFF60D4C1);
	ui_draw_text(buffer, left + 34, top + 47, "B", 25, 0xFF101722);
	ui_draw_text(buffer, left + 82, top + 45, "BLUFF", 27, 0xFFF2F5FA);
	ui_draw_text(buffer, left + 180, top + 44, "KEYBOARD SHORTCUTS", 17, 0xFFB5C0D0);
	ui_draw_text(buffer, left + 82, top + 68,
		"Select a window, launch an app, or change workspace.", 13, 0xFF8F9DAF);
	ui_fill_rect(buffer, left + 26, top + 88, panel_width - 52, 1, 0xFF354052);

	const char *bindings[][3] = {
		{"BLUFF_BIND_OVERVIEW", NULL, "Window overview"},
		{"BLUFF_BIND_CHEATSHEET", NULL, "Toggle shortcuts"},
		{"BLUFF_BIND_TERMINAL", "BLUFF_BIND_TERMINAL_RETURN", "Terminal"},
		{"BLUFF_BIND_FILE_MANAGER", "BLUFF_BIND_FILE_MANAGER_ALT", "File manager"},
		{"BLUFF_BIND_BROWSER", NULL, "Web browser"},
		{"BLUFF_BIND_LAUNCHER", NULL, "Application launcher"},
		{"BLUFF_BIND_EDITOR", NULL, "Text editor"},
		{"BLUFF_BIND_CLOSE_WINDOW", NULL, "Close focused window"},
		{"BLUFF_BIND_QUIT", NULL, "Quit BLUFF-WM"},
		{"BLUFF_BIND_FOCUS_LEFT", NULL, "Focus previous window"},
		{"BLUFF_BIND_FOCUS_RIGHT", NULL, "Focus next window"},
		{"BLUFF_BIND_MOVE_LEFT", NULL, "Move window left"},
		{"BLUFF_BIND_MOVE_RIGHT", NULL, "Move window right"},
		{"BLUFF_BIND_FOCUS_NEXT", NULL, "Cycle focus"},
		{"BLUFF_BIND_RESIZE_WIDTH_INCREASE", NULL, "Widen window"},
		{"BLUFF_BIND_RESIZE_WIDTH_DECREASE", NULL, "Narrow window"},
		{"BLUFF_BIND_RESIZE_HEIGHT_INCREASE", NULL, "Increase window height"},
		{"BLUFF_BIND_RESIZE_HEIGHT_DECREASE", NULL, "Decrease window height"},
		{"BLUFF_BIND_WORKSPACE_1", NULL, "Workspace 1"},
		{"BLUFF_BIND_WORKSPACE_2", NULL, "Workspace 2"},
		{"BLUFF_BIND_WORKSPACE_3", NULL, "Workspace 3"},
		{"BLUFF_BIND_WORKSPACE_4", NULL, "Workspace 4"},
		{"BLUFF_BIND_WORKSPACE_5", NULL, "Workspace 5"},
		{"BLUFF_BIND_WORKSPACE_6", NULL, "Workspace 6"},
		{"BLUFF_BIND_WORKSPACE_7", NULL, "Workspace 7"},
		{"BLUFF_BIND_WORKSPACE_8", NULL, "Workspace 8"},
		{"BLUFF_BIND_WORKSPACE_9", NULL, "Workspace 9"},
	};
	int column_width = (panel_width - 72) / 2;
	int first_y = top + 128;
	int available_height = panel_height - 176;
	int row_height = available_height / 18;
	if (row_height < 20) row_height = 20;
	if (row_height > 30) row_height = 30;
	const char *mod_name = getenv("BLUFF_MOD_KEY");
	if (!mod_name || !mod_name[0]) mod_name = "Super";
	char description[112];
	snprintf(description, sizeof(description), "MOD = %s    ESC closes this panel", mod_name);
	ui_draw_text(buffer, left + 28, top + panel_height - 24,
		description, 12, 0xFF8F9DAF);
	for (size_t i = 0; i < sizeof(bindings) / sizeof(bindings[0]); i++) {
		int column = i < 9 ? 0 : 1;
		int row = column == 0 ? (int)i : (int)(i - 9);
		int x = left + 28 + column * (column_width + 16);
		int y = first_y + row * row_height;
		const char *key = getenv(bindings[i][0]);
		const char *alternate = bindings[i][1] ? getenv(bindings[i][1]) : NULL;
		char key_display[80] = {0};
		char alternate_display[80] = {0};
		display_binding(key_display, sizeof(key_display), key);
		if (alternate && alternate[0]) {
			display_binding(alternate_display, sizeof(alternate_display), alternate);
			size_t used = strlen(key_display);
			snprintf(key_display + used, sizeof(key_display) - used,
				" / %s", alternate_display);
		}
		int key_width = (int)strlen(key_display) * 7 + 20;
		if (key_width > column_width / 2) key_width = column_width / 2;
		ui_fill_rect(buffer, x, y - 16, key_width, 24, 0xFF252F3E);
		ui_draw_text(buffer, x + 10, y, key_display, 12, 0xFF77DCCB);
		ui_draw_text(buffer, x + key_width + 10, y,
			bindings[i][2], 14, 0xFFE9EDF4);
	}
	ui_fill_rect(buffer, left + 28, top + panel_height - 44, panel_width - 56,
		1, 0xFF354052);
	ui_draw_text(buffer, left + panel_width - 300, top + panel_height - 24,
		"OVERVIEW: ARROWS / TAB  ENTER SELECTS", 12, 0xFF8F9DAF);
}

static void refresh_ui_scene(void) {
	destroy_ui_scene();
	if (!g_server || (!g_server->overview_active && !g_server->cheatsheet_active)) return;
	int ox, oy, width, height;
	if (!output_geometry(&ox, &oy, &width, &height)) return;
	struct ui_pixel_buffer *buffer = ui_buffer_create(width, height);
	if (!buffer) {
		fprintf(stderr, "BLUFF-WM: failed to allocate window overlay buffer\n");
		return;
	}
	if (g_server->cheatsheet_active) {
		draw_cheatsheet(buffer);
	} else {
		int count = 0;
		struct toplevel *t;
		wl_list_for_each(t, &g_server->toplevels, link) {
			if (t->mapped && t->workspace == g_server->active_workspace) count++;
		}
		int index = 0;
		wl_list_for_each(t, &g_server->toplevels, link) {
			if (!t->mapped || t->workspace != g_server->active_workspace) continue;
			int x, y, tile_width, tile_height;
			overview_geometry(index, count, g_server->outer_gap, g_server->inner_gap,
				width, height, &x, &y, &tile_width, &tile_height);
			uint32_t color = index == (int)g_server->overview_selection ?
				0xFF62D6C8 : 0xFF718096;
			ui_fill_rect(buffer, ox + x, oy + y, tile_width, 4, color);
			ui_fill_rect(buffer, ox + x, oy + y + tile_height - 4, tile_width, 4, color);
			ui_fill_rect(buffer, ox + x, oy + y, 4, tile_height, color);
			ui_fill_rect(buffer, ox + x + tile_width - 4, oy + y, 4, tile_height, color);
			ui_fill_rect(buffer, ox + x + 8, oy + y + 8, tile_width - 16, 24, 0xDD17212E);
			char label[180];
			const char *title = t->title[0] ? t->title : "Untitled";
			snprintf(label, sizeof(label), "%d: %.150s", index + 1, title);
			ui_draw_text(buffer, ox + x + 14, oy + y + 26, label, 13, 0xFFFFFFFF);
			index++;
		}
		ui_fill_rect(buffer, 0, height - 34, width, 34, 0xD917212E);
		ui_draw_text(buffer, 20, height - 12,
			count == 0 ? "NO WINDOWS OPEN" :
				"ARROWS OR TAB SELECT  ENTER FOCUS  ESC EXIT",
			13, 0xFFFFFFFF);
	}
	g_server->ui_scene = wlr_scene_tree_create(g_server->overlay_layer);
	if (!g_server->ui_scene) {
		fprintf(stderr, "BLUFF-WM: failed to create window overlay scene\n");
		wlr_buffer_drop(&buffer->base);
		return;
	}
	struct wlr_scene_buffer *scene_buffer =
		wlr_scene_buffer_create(g_server->ui_scene, &buffer->base);
	if (scene_buffer) {
		wlr_scene_node_set_position(&scene_buffer->node, ox, oy);
		wlr_scene_node_raise_to_top(&g_server->ui_scene->node);
	} else {
		fprintf(stderr, "BLUFF-WM: failed to create window overlay buffer node\n");
		destroy_ui_scene();
	}
	wlr_buffer_drop(&buffer->base);
}

static void reapply_layout(void) {
	if (!g_server) return;
	int ox, oy, ow, oh;
	if (!output_geometry(&ox, &oy, &ow, &oh)) return;
	int visible_count = 0;
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (t->mapped && t->workspace == g_server->active_workspace) visible_count++;
	}
	int focus_index = 0;
	int index = 0;
	struct toplevel *focused = focused_toplevel();
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (!t->mapped || t->workspace != g_server->active_workspace) continue;
		if (t == focused) focus_index = index;
		index++;
	}

	index = 0;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (!t->mapped || t->workspace != g_server->active_workspace) {
			if (t->scene) wlr_scene_node_set_enabled(&t->scene->node, false);
			continue;
		}
		wlr_scene_node_set_enabled(&t->scene->node, true);
		int x, y, width, height;
		if (g_server->overview_active && visible_count > 0) {
			overview_geometry(index, visible_count, g_server->outer_gap,
				g_server->inner_gap, ow, oh, &x, &y, &width, &height);
			width = width > 80 ? width - 16 : width;
			height = height > 80 ? height - 40 : height;
			x += ox + 8;
			y += oy + 32;
		} else {
			int columns = visible_count < 2 ? visible_count : 2;
			if (columns < 1) columns = 1;
			int available_width = ow - 2 * g_server->outer_gap -
				(columns - 1) * g_server->inner_gap;
			if (available_width < 1) available_width = ow > 0 ? ow : 1;
			int tile_width = available_width / columns;
			if (visible_count == 1) tile_width = available_width * 4 / 5;
			if (tile_width < 220) tile_width = 220;
			int available_height = oh - 2 * g_server->outer_gap;
			if (available_height < 1) available_height = oh > 0 ? oh : 1;
			int tile_height = available_height * 4 / 5;
			width = tile_width + t->resize_width;
			height = tile_height + t->resize_height;
			if (width < 180) width = 180;
			if (width > ow * 2) width = ow * 2;
			if (height < 160) height = 160;
			if (height > available_height) height = available_height;
			int scroll = focus_index > 1 ? (focus_index - 1) *
				(tile_width + g_server->inner_gap) : 0;
			x = ox + g_server->outer_gap + index *
				(tile_width + g_server->inner_gap) - scroll;
			if (visible_count == 1) x += (available_width - width) / 2;
			y = oy + g_server->outer_gap + (available_height - height) / 2;
		}
		wlr_scene_node_set_position(&t->scene->node, x, y);
		wlr_xdg_toplevel_set_tiled(t->xdg,
			WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
		wlr_xdg_toplevel_set_size(t->xdg, width, height);
		index++;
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
		wlr_xdg_toplevel_set_activated(t->xdg, true);
		wlr_seat_keyboard_notify_enter(g_server->seat, t->xdg->base->surface,
			g_server->keyboard ? g_server->keyboard->keycodes : NULL,
			g_server->keyboard ? g_server->keyboard->num_keycodes : 0,
			g_server->keyboard ? &g_server->keyboard->modifiers : NULL);
		reapply_layout();
		wlr_scene_node_raise_to_top(&t->scene->node);
		if (g_server->overview_active || g_server->cheatsheet_active) refresh_ui_scene();
	} else {
		wlr_seat_keyboard_notify_clear_focus(g_server->seat);
	}
}

static struct toplevel *topmost_toplevel(void) {
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (t->mapped && t->workspace == g_server->active_workspace) return t;
	}
	return NULL;
}

static void layer_surface_map(struct wl_listener *listener, void *data) {
	struct layer_surface_listener *layer =
		wl_container_of(listener, layer, map);
	(void)data;
	fprintf(stderr, "BLUFF-WM: mapped layer surface '%s'\n",
		layer->layer_surface->namespace ? layer->layer_surface->namespace : "unnamed");
	if (layer->layer_surface->current.keyboard_interactive !=
			ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE) {
		struct wlr_keyboard *keyboard = g_server->keyboard;
		wlr_seat_keyboard_notify_enter(g_server->seat,
			layer->layer_surface->surface,
			keyboard ? keyboard->keycodes : NULL,
			keyboard ? keyboard->num_keycodes : 0,
			keyboard ? &keyboard->modifiers : NULL);
	}
}

static void layer_surface_unmap(struct wl_listener *listener, void *data) {
	struct layer_surface_listener *layer =
		wl_container_of(listener, layer, unmap);
	(void)data;
	if (g_server->seat->keyboard_state.focused_surface ==
			layer->layer_surface->surface)
		focus_toplevel(topmost_toplevel());
}

static void layer_surface_destroy(struct wl_listener *listener, void *data) {
	struct layer_surface_listener *layer =
		wl_container_of(listener, layer, destroy);
	(void)data;
	if (layer->configure_idle) wl_event_source_remove(layer->configure_idle);
	wl_list_remove(&layer->commit.link);
	wl_list_remove(&layer->map.link);
	wl_list_remove(&layer->unmap.link);
	wl_list_remove(&layer->destroy.link);
	free(layer);
}

static void configure_layer_surface(struct layer_surface_listener *layer) {
	if (layer->configured) return;
#if BLUFF_WLROOTS_020
	if (!layer->layer_surface->initialized) return;
#endif
	struct wlr_box full_area;
	wlr_output_layout_get_box(g_server->output_layout,
		layer->layer_surface->output, &full_area);
	struct wlr_box usable_area = full_area;
	wlr_scene_layer_surface_v1_configure(layer->scene_layer,
		&full_area, &usable_area);
	layer->configured = true;
}

static void layer_surface_commit(struct wl_listener *listener, void *data) {
	struct layer_surface_listener *layer =
		wl_container_of(listener, layer, commit);
	(void)data;
	configure_layer_surface(layer);
}

static void layer_surface_configure_idle(void *data) {
	struct layer_surface_listener *layer = data;
	layer->configure_idle = NULL;
	configure_layer_surface(layer);
}

static void handle_new_layer_surface(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_layer_surface_v1 *layer_surface = data;
	if (!layer_surface->output) layer_surface->output = first_output();
	if (!layer_surface->output) {
		fprintf(stderr, "BLUFF-WM: no output available for layer surface\n");
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}

	struct wlr_scene_tree *parent;
	switch (layer_surface->pending.layer) {
	case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND:
		parent = g_server->background_layer;
		break;
	case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM:
		parent = g_server->bottom_layer;
		break;
	case ZWLR_LAYER_SHELL_V1_LAYER_TOP:
		parent = g_server->top_layer;
		break;
	case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:
		parent = g_server->overlay_layer;
		break;
	default:
		fprintf(stderr, "BLUFF-WM: invalid layer surface layer\n");
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}
	struct wlr_scene_layer_surface_v1 *scene_layer =
		wlr_scene_layer_surface_v1_create(parent, layer_surface);
	if (!scene_layer) {
		fprintf(stderr, "BLUFF-WM: failed to create layer surface scene\n");
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}
	struct layer_surface_listener *layer = calloc(1, sizeof(*layer));
	if (!layer) {
		fprintf(stderr, "BLUFF-WM: failed to track layer surface\n");
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}
	layer->layer_surface = layer_surface;
	layer->scene_layer = scene_layer;
	layer->commit.notify = layer_surface_commit;
	wl_signal_add(&layer_surface->surface->events.commit, &layer->commit);
	layer->map.notify = layer_surface_map;
	wl_signal_add(&layer_surface->surface->events.map, &layer->map);
	layer->unmap.notify = layer_surface_unmap;
	wl_signal_add(&layer_surface->surface->events.unmap, &layer->unmap);
	layer->destroy.notify = layer_surface_destroy;
	wl_signal_add(&layer_surface->events.destroy, &layer->destroy);
	layer->configure_idle = wl_event_loop_add_idle(
		wl_display_get_event_loop(g_server->display),
		layer_surface_configure_idle, layer);
}

static void toplevel_map(struct wl_listener *listener, void *data) {
	struct toplevel *t = wl_container_of(listener, t, map);
	if (t->mapped) return;
	t->mapped = true;
	t->workspace = g_server->active_workspace;
	snprintf(t->title, sizeof(t->title), "%s", t->xdg->title ? t->xdg->title : "UNTITLED");
	fprintf(stderr, "BLUFF-WM: mapped window app_id='%s' title='%s'\n",
		t->xdg->app_id ? t->xdg->app_id : "unknown", t->title);
	wl_list_insert(&g_server->toplevels, &t->link);
	reapply_layout();
	focus_toplevel(t);
}

static void toplevel_unmap(struct wl_listener *listener, void *data) {
	struct toplevel *t = wl_container_of(listener, t, unmap);
	bool was_focused = focused_toplevel() == t;
	int workspace = t->workspace;
	t->mapped = false;
	wlr_scene_node_set_enabled(&t->scene->node, false);
	reapply_layout();
	if (was_focused) {
		struct toplevel *replacement = NULL;
		struct toplevel *candidate;
		wl_list_for_each(candidate, &g_server->toplevels, link) {
			if (candidate->mapped && candidate->workspace == workspace) {
				replacement = candidate;
				break;
			}
		}
		focus_toplevel(replacement);
	}
	if (g_server->overview_active) refresh_ui_scene();
}

static void toplevel_destroy(struct wl_listener *listener, void *data) {
	struct toplevel *t = wl_container_of(listener, t, destroy);
	(void)data;
	wl_list_remove(&t->map.link);
	wl_list_remove(&t->unmap.link);
	wl_list_remove(&t->destroy.link);
	wl_list_remove(&t->commit.link);
	wl_list_remove(&t->link);
	free(t);
	reapply_layout();
	if (g_server->overview_active) refresh_ui_scene();
}

static void toplevel_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct toplevel *t = wl_container_of(listener, t, commit);
	if (!t->mapped) return;
	char title[sizeof(t->title)];
	snprintf(title, sizeof(title), "%s", t->xdg->title ? t->xdg->title : "UNTITLED");
	bool title_changed = strcmp(t->title, title) != 0;
	if (title_changed) snprintf(t->title, sizeof(t->title), "%s", title);
	reapply_layout();
	if (title_changed && g_server->overview_active) refresh_ui_scene();
}

static void pending_toplevel_destroy(struct wl_listener *listener, void *data) {
	struct pending_toplevel *pending =
		wl_container_of(listener, pending, destroy);
	(void)data;
	if (pending->configure_idle) wl_event_source_remove(pending->configure_idle);
	wl_list_remove(&pending->commit.link);
	wl_list_remove(&pending->destroy.link);
	free(pending);
}

static void configure_pending_toplevel(struct pending_toplevel *pending) {
	struct wlr_xdg_surface *xdg = pending->xdg;
	if (!xdg->initialized) return;
	if (pending->configure_idle) {
		wl_event_source_remove(pending->configure_idle);
		pending->configure_idle = NULL;
	}
	wl_list_remove(&pending->commit.link);
	wl_list_remove(&pending->destroy.link);
	struct wlr_xdg_toplevel *xdg_toplevel = xdg->toplevel;
	struct toplevel *t = calloc(1, sizeof(*t));
	if (!t) {
		fprintf(stderr, "BLUFF-WM: failed to allocate toplevel state\n");
		free(pending);
		return;
	}
	t->server = g_server;
	t->xdg = xdg_toplevel;
	t->scene = wlr_scene_xdg_surface_create(g_server->window_layer, xdg);
	if (!t->scene) {
		fprintf(stderr, "BLUFF-WM: failed to create scene for app_id='%s'\n",
			xdg_toplevel->app_id ? xdg_toplevel->app_id : "");
		free(t);
		free(pending);
		return;
	}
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
	fprintf(stderr, "BLUFF-WM: configured toplevel app_id='%s' title='%s'\n",
		xdg_toplevel->app_id ? xdg_toplevel->app_id : "",
		xdg_toplevel->title ? xdg_toplevel->title : "");
	free(pending);
}

static void pending_toplevel_commit(struct wl_listener *listener, void *data) {
	struct pending_toplevel *pending =
		wl_container_of(listener, pending, commit);
	(void)data;
	configure_pending_toplevel(pending);
}

static void pending_toplevel_configure_idle(void *data) {
	struct pending_toplevel *pending = data;
	pending->configure_idle = NULL;
	configure_pending_toplevel(pending);
}

static void handle_new_xdg_toplevel(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_xdg_toplevel *xdg_toplevel = data;
	struct pending_toplevel *pending = calloc(1, sizeof(*pending));
	if (!pending) {
		fprintf(stderr, "BLUFF-WM: failed to track new toplevel\n");
		return;
	}
	pending->xdg = xdg_toplevel->base;
	pending->commit.notify = pending_toplevel_commit;
	wl_signal_add(&pending->xdg->surface->events.commit, &pending->commit);
	pending->destroy.notify = pending_toplevel_destroy;
	wl_signal_add(&pending->xdg->events.destroy, &pending->destroy);
	pending->configure_idle = wl_event_loop_add_idle(
		wl_display_get_event_loop(g_server->display),
		pending_toplevel_configure_idle, pending);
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

static void output_frame_destroy(struct wl_listener *listener, void *data) {
	struct output_frame_listener *frame =
		wl_container_of(listener, frame, destroy);
	(void)data;
	wl_list_remove(&frame->frame.link);
	wl_list_remove(&frame->destroy.link);
	free(frame);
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
	if (output->width == 0 || output->height == 0) {
		struct wlr_output_mode *mode = wlr_output_preferred_mode(output);
		if (mode) wlr_output_state_set_mode(&state, mode);
		else wlr_output_state_set_custom_mode(&state, 1920, 1080, 60000);
	}
	bool committed = wlr_output_commit_state(output, &state);
	wlr_output_state_finish(&state);
	if (!committed) {
		fprintf(stderr, "BLUFF-WM: failed to enable output %s (%ux%u)\n",
			output->name, output->width, output->height);
		return;
	}
	wlr_output_layout_add_auto(g_server->output_layout, output);
	struct wlr_scene_output *scene_output = wlr_scene_output_create(g_server->scene, output);
	struct wlr_output_layout_output *lo = wlr_output_layout_get(g_server->output_layout, output);
	wlr_scene_output_layout_add_output(g_server->scene_layout, lo, scene_output);
	wlr_xcursor_manager_load(g_server->cursor_manager, output->scale);
	wlr_cursor_set_xcursor(g_server->cursor, g_server->cursor_manager, "default");
	struct output_frame_listener *frame = calloc(1, sizeof(*frame));
	if (frame) {
		frame->output = output;
		frame->frame.notify = output_frame;
		wl_signal_add(&output->events.frame, &frame->frame);
		frame->destroy.notify = output_frame_destroy;
		wl_signal_add(&output->events.destroy, &frame->destroy);
	}
	reapply_layout();
	refresh_ui_scene();
}

static bool binding_matches(const char *environment_name, xkb_keysym_t symbol,
		uint32_t modifiers) {
	static const char *reported_invalid[64];
	static size_t reported_invalid_count;
	const char *binding = getenv(environment_name);
	if (!binding || !binding[0]) return false;
	char copy[160];
	if (strlen(binding) >= sizeof(copy)) {
		goto invalid_binding;
	}
	strcpy(copy, binding);
	uint32_t required = 0;
	char *key_name = NULL;
	char *save = NULL;
	for (char *part = strtok_r(copy, "+", &save); part;
			part = strtok_r(NULL, "+", &save)) {
		if (strcasecmp(part, "MOD") == 0 || strcasecmp(part, "Super") == 0) {
			const char *mod_name = getenv("BLUFF_MOD_KEY");
			if (mod_name && strcasecmp(mod_name, "Alt") == 0)
				required |= WLR_MODIFIER_ALT;
			else if (mod_name && (strcasecmp(mod_name, "Ctrl") == 0 ||
					strcasecmp(mod_name, "Control") == 0))
				required |= WLR_MODIFIER_CTRL;
			else
				required |= WLR_MODIFIER_LOGO;
		} else if (strcasecmp(part, "Logo") == 0)
			required |= WLR_MODIFIER_LOGO;
		else if (strcasecmp(part, "Alt") == 0)
			required |= WLR_MODIFIER_ALT;
		else if (strcasecmp(part, "Ctrl") == 0 || strcasecmp(part, "Control") == 0)
			required |= WLR_MODIFIER_CTRL;
		else if (strcasecmp(part, "Shift") == 0)
			required |= WLR_MODIFIER_SHIFT;
		else if (key_name)
			goto invalid_binding;
		else
			key_name = part;
	}
	if (!key_name) goto invalid_binding;
	uint32_t relevant = WLR_MODIFIER_LOGO | WLR_MODIFIER_ALT |
		WLR_MODIFIER_CTRL | WLR_MODIFIER_SHIFT;
	if (strcasecmp(key_name, "Equals") == 0) key_name = "equal";
	xkb_keysym_t expected = xkb_keysym_from_name(key_name, XKB_KEYSYM_CASE_INSENSITIVE);
	if (expected == XKB_KEY_NoSymbol) goto invalid_binding;
	if ((modifiers & relevant) != required) return false;
	if (symbol == XKB_KEY_plus) symbol = XKB_KEY_equal;
	if (symbol == XKB_KEY_underscore) symbol = XKB_KEY_minus;
	if (expected == XKB_KEY_plus) expected = XKB_KEY_equal;
	if (expected == XKB_KEY_underscore) expected = XKB_KEY_minus;
	return xkb_keysym_to_lower(symbol) == xkb_keysym_to_lower(expected);

invalid_binding:
	for (size_t i = 0; i < reported_invalid_count; i++) {
		if (strcmp(reported_invalid[i], environment_name) == 0) return false;
	}
	if (reported_invalid_count < sizeof(reported_invalid) / sizeof(reported_invalid[0]))
		reported_invalid[reported_invalid_count++] = environment_name;
	fprintf(stderr, "BLUFF-WM: ignoring invalid key binding %s=%s\n",
		environment_name, binding);
	return false;
}

static bool xkb_modifier_active(struct wlr_keyboard *keyboard, const char *name) {
	xkb_mod_index_t index = xkb_keymap_mod_get_index(keyboard->keymap, name);
	return index != XKB_MOD_INVALID &&
		xkb_state_mod_index_is_active(keyboard->xkb_state, index,
			XKB_STATE_MODS_EFFECTIVE) > 0;
}

static uint32_t active_modifiers(struct wlr_keyboard *keyboard) {
	uint32_t modifiers = 0;
	if (xkb_modifier_active(keyboard, XKB_MOD_NAME_SHIFT))
		modifiers |= WLR_MODIFIER_SHIFT;
	if (xkb_modifier_active(keyboard, XKB_MOD_NAME_CTRL))
		modifiers |= WLR_MODIFIER_CTRL;
	if (xkb_modifier_active(keyboard, XKB_MOD_NAME_ALT))
		modifiers |= WLR_MODIFIER_ALT;
	if (xkb_modifier_active(keyboard, XKB_MOD_NAME_LOGO))
		modifiers |= WLR_MODIFIER_LOGO;
	return modifiers;
}

static bool consume_swallowed_keycode(uint32_t keycode) {
	for (size_t i = 0; i < g_server->swallowed_keycode_count; i++) {
		if (g_server->swallowed_keycodes[i] != keycode) continue;
		g_server->swallowed_keycode_count--;
		g_server->swallowed_keycodes[i] =
			g_server->swallowed_keycodes[g_server->swallowed_keycode_count];
		return true;
	}
	return false;
}

static void remember_swallowed_keycode(uint32_t keycode) {
	for (size_t i = 0; i < g_server->swallowed_keycode_count; i++) {
		if (g_server->swallowed_keycodes[i] == keycode) return;
	}
	if (g_server->swallowed_keycode_count == WLR_KEYBOARD_KEYS_CAP) return;
	g_server->swallowed_keycodes[g_server->swallowed_keycode_count++] = keycode;
}

static bool matches_any_binding(xkb_keysym_t symbol, uint32_t modifiers) {
	static const char *const names[] = {
		"BLUFF_BIND_OVERVIEW", "BLUFF_BIND_CHEATSHEET", "BLUFF_BIND_TERMINAL",
		"BLUFF_BIND_TERMINAL_RETURN", "BLUFF_BIND_FILE_MANAGER",
		"BLUFF_BIND_FILE_MANAGER_ALT", "BLUFF_BIND_BROWSER", "BLUFF_BIND_LAUNCHER",
		"BLUFF_BIND_EDITOR", "BLUFF_BIND_CLOSE_WINDOW", "BLUFF_BIND_QUIT",
		"BLUFF_BIND_FOCUS_LEFT", "BLUFF_BIND_FOCUS_RIGHT", "BLUFF_BIND_MOVE_LEFT",
		"BLUFF_BIND_MOVE_RIGHT", "BLUFF_BIND_FOCUS_NEXT",
		"BLUFF_BIND_RESIZE_WIDTH_INCREASE", "BLUFF_BIND_RESIZE_WIDTH_DECREASE",
		"BLUFF_BIND_RESIZE_HEIGHT_INCREASE", "BLUFF_BIND_RESIZE_HEIGHT_DECREASE",
		"BLUFF_BIND_WORKSPACE_1", "BLUFF_BIND_WORKSPACE_2", "BLUFF_BIND_WORKSPACE_3",
		"BLUFF_BIND_WORKSPACE_4", "BLUFF_BIND_WORKSPACE_5", "BLUFF_BIND_WORKSPACE_6",
		"BLUFF_BIND_WORKSPACE_7", "BLUFF_BIND_WORKSPACE_8", "BLUFF_BIND_WORKSPACE_9",
	};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (binding_matches(names[i], symbol, modifiers)) return true;
	}
	return false;
}

static struct toplevel *workspace_window_at(size_t index) {
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (!t->mapped || t->workspace != g_server->active_workspace) continue;
		if (index-- == 0) return t;
	}
	return NULL;
}

static size_t workspace_window_count(void) {
	size_t count = 0;
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (t->mapped && t->workspace == g_server->active_workspace) count++;
	}
	return count;
}

static struct toplevel *adjacent_window(struct toplevel *current, int direction) {
	if (!current || wl_list_empty(&g_server->toplevels)) return NULL;
	struct wl_list *head = &g_server->toplevels;
	struct wl_list *node = direction > 0 ? current->link.next : current->link.prev;
	while (node != &current->link) {
		if (node == head) node = direction > 0 ? node->next : node->prev;
		if (node == &current->link) break;
		struct toplevel *candidate = wl_container_of(node, candidate, link);
		if (candidate->mapped && candidate->workspace == g_server->active_workspace)
			return candidate;
		node = direction > 0 ? node->next : node->prev;
	}
	return current;
}

static struct toplevel *linear_workspace_neighbor(struct toplevel *current, int direction) {
	if (!current) return NULL;
	struct wl_list *head = &g_server->toplevels;
	struct wl_list *node = direction > 0 ? current->link.next : current->link.prev;
	while (node != head) {
		struct toplevel *candidate = wl_container_of(node, candidate, link);
		if (candidate->mapped && candidate->workspace == g_server->active_workspace)
			return candidate;
		node = direction > 0 ? node->next : node->prev;
	}
	return NULL;
}

static void switch_workspace(int workspace) {
	g_server->active_workspace = workspace;
	g_server->overview_active = false;
	g_server->cheatsheet_active = false;
	destroy_ui_scene();
	reapply_layout();
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (t->mapped && t->workspace == workspace) {
			focus_toplevel(t);
			return;
		}
	}
	focus_toplevel(NULL);
}

static void close_overview(bool focus_selection) {
	struct toplevel *selected = focus_selection ?
		workspace_window_at(g_server->overview_selection) : focused_toplevel();
	g_server->overview_active = false;
	destroy_ui_scene();
	reapply_layout();
	if (selected) focus_toplevel(selected);
}

static void open_overview(void) {
	if (g_server->overview_active) {
		close_overview(false);
		return;
	}
	g_server->cheatsheet_active = false;
	destroy_ui_scene();
	g_server->overview_active = true;
	g_server->overview_selection = 0;
	struct toplevel *focused = focused_toplevel();
	size_t index = 0;
	struct toplevel *t;
	wl_list_for_each(t, &g_server->toplevels, link) {
		if (!t->mapped || t->workspace != g_server->active_workspace) continue;
		if (t == focused) {
			g_server->overview_selection = index;
			break;
		}
		index++;
	}
	reapply_layout();
	refresh_ui_scene();
}

static void close_cheatsheet(void) {
	g_server->cheatsheet_active = false;
	destroy_ui_scene();
	reapply_layout();
}

static void move_overview_selection(int direction) {
	size_t count = workspace_window_count();
	if (count < 2) return;
	if (direction == 1) g_server->overview_selection = (g_server->overview_selection + 1) % count;
	else if (direction == -1)
		g_server->overview_selection = g_server->overview_selection == 0 ?
			count - 1 : g_server->overview_selection - 1;
	else {
		int columns = 1;
		while ((size_t)(columns * columns) < count) columns++;
		if (columns > 4) columns = 4;
		if (direction == 2 && g_server->overview_selection + (size_t)columns < count)
			g_server->overview_selection += (size_t)columns;
		if (direction == -2 && g_server->overview_selection >= (size_t)columns)
			g_server->overview_selection -= (size_t)columns;
	}
	refresh_ui_scene();
}

static void keyboard_key(struct wl_listener *listener, void *data) {
	struct keyboard_listener *key_listener =
		wl_container_of(listener, key_listener, listener);
	struct wlr_keyboard *keyboard = key_listener->keyboard;
	struct wlr_keyboard_key_event *event = data;
	const xkb_keysym_t *syms = NULL;
	size_t count = xkb_state_key_get_syms(keyboard->xkb_state,
		event->keycode + 8, &syms);
	uint32_t modifiers = active_modifiers(keyboard);
	xkb_keysym_t symbol = count > 0 ? syms[0] : XKB_KEY_NoSymbol;
	bool pressed = event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
	bool handled = !pressed && consume_swallowed_keycode(event->keycode);
	if (!pressed && !handled) handled = matches_any_binding(symbol, modifiers);
	bool ctrl_alt = (modifiers & WLR_MODIFIER_CTRL) &&
		(modifiers & WLR_MODIFIER_ALT);
	bool vt_key = ctrl_alt && symbol >= XKB_KEY_F1 && symbol <= XKB_KEY_F12;
	if (vt_key) {
		if (pressed) {
			unsigned vt = (unsigned)(symbol - XKB_KEY_F1) + 1;
			fprintf(stderr, "BLUFF-WM: keybind action='switch_vt' target=%u matched\n", vt);
			if (g_server->session) {
				if (!wlr_session_change_vt(g_server->session, vt))
					fprintf(stderr, "BLUFF-WM: failed to switch to VT %u\n", vt);
			} else {
				fprintf(stderr,
					"BLUFF-WM: VT switching requires an active logind/libseat session; nested mode cannot switch the host TTY\n");
			}
		}
		handled = g_server->session != NULL;
	}

	if (g_server->overview_active) {
		if (handled) return;
		handled = true;
		if (pressed && symbol == XKB_KEY_Escape) {
			fprintf(stderr, "BLUFF-WM: keybind action='close_overview' key='Escape' matched\n");
			close_overview(false);
		} else if (pressed) {
			if (binding_matches("BLUFF_BIND_OVERVIEW", symbol, modifiers)) {
				log_binding_match("close_overview", "BLUFF_BIND_OVERVIEW", NULL);
				close_overview(false);
			} else if (symbol == XKB_KEY_Return || symbol == XKB_KEY_KP_Enter) {
				fprintf(stderr, "BLUFF-WM: keybind action='select_overview_window' key='Enter' matched\n");
				close_overview(true);
			} else if (symbol == XKB_KEY_Left) {
				fprintf(stderr, "BLUFF-WM: keybind action='overview_left' key='Left' matched\n");
				move_overview_selection(-1);
			} else if (symbol == XKB_KEY_Right || symbol == XKB_KEY_Tab) {
				fprintf(stderr, "BLUFF-WM: keybind action='overview_next' key='Right/Tab' matched\n");
				move_overview_selection(1);
			} else if (symbol == XKB_KEY_Up) {
				fprintf(stderr, "BLUFF-WM: keybind action='overview_up' key='Up' matched\n");
				move_overview_selection(-2);
			} else if (symbol == XKB_KEY_Down) {
				fprintf(stderr, "BLUFF-WM: keybind action='overview_down' key='Down' matched\n");
				move_overview_selection(2);
			}
		}
		if (pressed) remember_swallowed_keycode(event->keycode);
		return;
	}

	if (g_server->cheatsheet_active && pressed) {
		if (symbol == XKB_KEY_Escape) {
			fprintf(stderr, "BLUFF-WM: keybind action='close_cheatsheet' key='Escape' matched\n");
			close_cheatsheet();
			remember_swallowed_keycode(event->keycode);
			return;
		}
		if (binding_matches("BLUFF_BIND_CHEATSHEET", symbol, modifiers)) {
			log_binding_match("close_cheatsheet", "BLUFF_BIND_CHEATSHEET", NULL);
			close_cheatsheet();
			remember_swallowed_keycode(event->keycode);
			return;
		}
	}

	if (g_server->cheatsheet_active && !pressed &&
				binding_matches("BLUFF_BIND_CHEATSHEET", symbol, modifiers)) {
		return;
	}

	if (pressed) {
		if (!handled && binding_matches("BLUFF_BIND_OVERVIEW", symbol, modifiers)) {
			log_binding_match("overview", "BLUFF_BIND_OVERVIEW", NULL);
			open_overview();
			handled = true;
		} else if (!handled && binding_matches("BLUFF_BIND_CHEATSHEET", symbol, modifiers)) {
			log_binding_match("cheatsheet", "BLUFF_BIND_CHEATSHEET", NULL);
			g_server->cheatsheet_active = true;
			reapply_layout();
			refresh_ui_scene();
			handled = true;
		} else if (!handled && (binding_matches("BLUFF_BIND_TERMINAL", symbol, modifiers) ||
				binding_matches("BLUFF_BIND_TERMINAL_RETURN", symbol, modifiers))) {
			log_binding_match("terminal", "BLUFF_BIND_TERMINAL",
				"BLUFF_BIND_TERMINAL_RETURN");
			spawn_command("terminal", getenv("BLUFF_TERMINAL"));
			handled = true;
		} else if (!handled && (binding_matches("BLUFF_BIND_FILE_MANAGER", symbol, modifiers) ||
				binding_matches("BLUFF_BIND_FILE_MANAGER_ALT", symbol, modifiers))) {
			log_binding_match("file_manager", "BLUFF_BIND_FILE_MANAGER",
				"BLUFF_BIND_FILE_MANAGER_ALT");
			spawn_command("file_manager", getenv("BLUFF_FILE_MANAGER"));
			handled = true;
		} else if (!handled && binding_matches("BLUFF_BIND_BROWSER", symbol, modifiers)) {
			log_binding_match("browser", "BLUFF_BIND_BROWSER", NULL);
			spawn_command("browser", getenv("BLUFF_BROWSER"));
			handled = true;
		} else if (!handled && binding_matches("BLUFF_BIND_LAUNCHER", symbol, modifiers)) {
			log_binding_match("launcher", "BLUFF_BIND_LAUNCHER", NULL);
			spawn_command("launcher", getenv("BLUFF_LAUNCHER"));
			handled = true;
		} else if (!handled && binding_matches("BLUFF_BIND_EDITOR", symbol, modifiers)) {
			log_binding_match("editor", "BLUFF_BIND_EDITOR", NULL);
			spawn_command("editor", getenv("BLUFF_EDITOR"));
			handled = true;
		} else if (!handled && binding_matches("BLUFF_BIND_CLOSE_WINDOW", symbol, modifiers)) {
			log_binding_match("close_window", "BLUFF_BIND_CLOSE_WINDOW", NULL);
			struct toplevel *focused = focused_toplevel();
			if (focused) wlr_xdg_toplevel_send_close(focused->xdg);
			else fprintf(stderr, "BLUFF-WM: close-window binding has no focused window\n");
			handled = true;
		} else if (!handled && binding_matches("BLUFF_BIND_QUIT", symbol, modifiers)) {
			log_binding_match("quit", "BLUFF_BIND_QUIT", NULL);
			wl_display_terminate(g_server->display);
			handled = true;
		} else if (!handled && (binding_matches("BLUFF_BIND_FOCUS_LEFT", symbol, modifiers) ||
				binding_matches("BLUFF_BIND_FOCUS_RIGHT", symbol, modifiers))) {
			int direction = binding_matches("BLUFF_BIND_FOCUS_LEFT", symbol, modifiers) ? -1 : 1;
			log_binding_match(direction < 0 ? "focus_left" : "focus_right",
				direction < 0 ? "BLUFF_BIND_FOCUS_LEFT" : "BLUFF_BIND_FOCUS_RIGHT", NULL);
			struct toplevel *focused = focused_toplevel();
			struct toplevel *next = adjacent_window(focused, direction);
			if (next) focus_toplevel(next);
			else fprintf(stderr, "BLUFF-WM: focus binding has no window to focus\n");
			handled = true;
		} else if (!handled && (binding_matches("BLUFF_BIND_MOVE_LEFT", symbol, modifiers) ||
				binding_matches("BLUFF_BIND_MOVE_RIGHT", symbol, modifiers))) {
			struct toplevel *focused = focused_toplevel();
			bool move_left = binding_matches("BLUFF_BIND_MOVE_LEFT", symbol, modifiers);
			log_binding_match(move_left ? "move_left" : "move_right",
				move_left ? "BLUFF_BIND_MOVE_LEFT" : "BLUFF_BIND_MOVE_RIGHT", NULL);
			struct toplevel *neighbor = linear_workspace_neighbor(focused, move_left ? -1 : 1);
			if (focused && neighbor) {
				if (move_left) {
					wl_list_remove(&focused->link);
					wl_list_insert(neighbor->link.prev, &focused->link);
				} else {
					wl_list_remove(&focused->link);
					wl_list_insert(&neighbor->link, &focused->link);
				}
				reapply_layout();
			} else fprintf(stderr, "BLUFF-WM: move binding needs a focused window and a neighbor\n");
			handled = true;
		} else if (!handled && binding_matches("BLUFF_BIND_FOCUS_NEXT", symbol, modifiers)) {
			log_binding_match("focus_next", "BLUFF_BIND_FOCUS_NEXT", NULL);
			struct toplevel *focused = focused_toplevel();
			struct toplevel *next = adjacent_window(focused, 1);
			if (next) focus_toplevel(next);
			else fprintf(stderr, "BLUFF-WM: focus-next binding has no window to focus\n");
			handled = true;
		} else if (!handled &&
				(binding_matches("BLUFF_BIND_RESIZE_WIDTH_INCREASE", symbol, modifiers) ||
				 binding_matches("BLUFF_BIND_RESIZE_WIDTH_DECREASE", symbol, modifiers) ||
				 binding_matches("BLUFF_BIND_RESIZE_HEIGHT_INCREASE", symbol, modifiers) ||
				 binding_matches("BLUFF_BIND_RESIZE_HEIGHT_DECREASE", symbol, modifiers))) {
			struct toplevel *focused = focused_toplevel();
			if (focused) {
				bool width_binding = binding_matches("BLUFF_BIND_RESIZE_WIDTH_INCREASE", symbol, modifiers) ||
					binding_matches("BLUFF_BIND_RESIZE_WIDTH_DECREASE", symbol, modifiers);
				bool increase = binding_matches("BLUFF_BIND_RESIZE_WIDTH_INCREASE", symbol, modifiers) ||
					binding_matches("BLUFF_BIND_RESIZE_HEIGHT_INCREASE", symbol, modifiers);
				const char *resize_binding = binding_matches("BLUFF_BIND_RESIZE_WIDTH_INCREASE", symbol, modifiers) ?
					"BLUFF_BIND_RESIZE_WIDTH_INCREASE" :
					binding_matches("BLUFF_BIND_RESIZE_WIDTH_DECREASE", symbol, modifiers) ?
					"BLUFF_BIND_RESIZE_WIDTH_DECREASE" :
					binding_matches("BLUFF_BIND_RESIZE_HEIGHT_INCREASE", symbol, modifiers) ?
					"BLUFF_BIND_RESIZE_HEIGHT_INCREASE" : "BLUFF_BIND_RESIZE_HEIGHT_DECREASE";
				log_binding_match(width_binding ? "resize_width" : "resize_height",
					resize_binding, NULL);
				int delta = increase ? 40 : -40;
				if (width_binding)
					focused->resize_width += delta;
				else
					focused->resize_height += delta;
				reapply_layout();
			} else fprintf(stderr, "BLUFF-WM: resize binding has no focused window\n");
			handled = true;
		} else if (!handled) {
			static const char *const workspace_bindings[] = {
				"BLUFF_BIND_WORKSPACE_1", "BLUFF_BIND_WORKSPACE_2", "BLUFF_BIND_WORKSPACE_3",
				"BLUFF_BIND_WORKSPACE_4", "BLUFF_BIND_WORKSPACE_5", "BLUFF_BIND_WORKSPACE_6",
				"BLUFF_BIND_WORKSPACE_7", "BLUFF_BIND_WORKSPACE_8", "BLUFF_BIND_WORKSPACE_9",
			};
			for (int i = 0; i < 9; i++) {
				if (binding_matches(workspace_bindings[i], symbol, modifiers)) {
					char action[24];
					snprintf(action, sizeof(action), "workspace_%d", i + 1);
					log_binding_match(action, workspace_bindings[i], NULL);
					switch_workspace(i);
					handled = true;
					break;
				}
			}
		}
	}
	if (pressed && handled) remember_swallowed_keycode(event->keycode);
	if (!handled) wlr_seat_keyboard_notify_key(g_server->seat,
		event->time_msec, event->keycode, event->state);
}

static void keyboard_modifiers(struct wl_listener *listener, void *data) {
	struct keyboard_listener *key_listener =
		wl_container_of(listener, key_listener, listener);
	struct wlr_keyboard *keyboard = key_listener->keyboard;
	(void)data;
	g_server->keyboard = keyboard;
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

static void input_device_destroy(struct wl_listener *listener, void *data) {
	struct input_listener_bundle *bundle =
		wl_container_of(listener, bundle, device_destroy);
	(void)data;
	for (size_t i = 0; i < bundle->listener_count; i++) {
		wl_list_remove(&bundle->listeners[i]->link);
		free(bundle->listeners[i]);
	}
	wl_list_remove(&bundle->device_destroy.link);
	free(bundle);
}

static void track_input_listener(struct input_listener_bundle *bundle,
		struct wl_listener *listener) {
	if (listener && bundle->listener_count <
			sizeof(bundle->listeners) / sizeof(bundle->listeners[0]))
		bundle->listeners[bundle->listener_count++] = listener;
}

static void handle_new_input(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_input_device *device = data;
	struct input_listener_bundle *bundle = calloc(1, sizeof(*bundle));
	if (!bundle) {
		fprintf(stderr, "BLUFF-WM: failed to allocate input listener tracking\n");
		return;
	}
	bundle->device_destroy.notify = input_device_destroy;
	wl_signal_add(&device->events.destroy, &bundle->device_destroy);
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
		struct keyboard_listener *key_listener = calloc(1, sizeof(*key_listener));
		struct keyboard_listener *mod_listener = calloc(1, sizeof(*mod_listener));
		if (key_listener) {
			key_listener->keyboard = keyboard;
			key_listener->listener.notify = keyboard_key;
			wl_signal_add(&keyboard->events.key, &key_listener->listener);
			track_input_listener(bundle, &key_listener->listener);
		}
		if (mod_listener) {
			mod_listener->keyboard = keyboard;
			mod_listener->listener.notify = keyboard_modifiers;
			wl_signal_add(&keyboard->events.modifiers, &mod_listener->listener);
			track_input_listener(bundle, &mod_listener->listener);
		}
		g_server->seat_capabilities |= WL_SEAT_CAPABILITY_KEYBOARD;
	}
	if (device->type == WLR_INPUT_DEVICE_POINTER) {
		wlr_cursor_attach_input_device(g_server->cursor, device);
		struct wlr_pointer *pointer = wlr_pointer_from_input_device(device);
		struct wl_listener *motion = calloc(1, sizeof(*motion));
		struct wl_listener *absolute = calloc(1, sizeof(*absolute));
		struct wl_listener *button = calloc(1, sizeof(*button));
		struct wl_listener *axis = calloc(1, sizeof(*axis));
		struct wl_listener *frame = calloc(1, sizeof(*frame));
		if (motion) { motion->notify = cursor_motion; wl_signal_add(&pointer->events.motion, motion); track_input_listener(bundle, motion); }
		if (absolute) { absolute->notify = cursor_motion_absolute; wl_signal_add(&pointer->events.motion_absolute, absolute); track_input_listener(bundle, absolute); }
		if (button) { button->notify = cursor_button; wl_signal_add(&pointer->events.button, button); track_input_listener(bundle, button); }
		if (axis) { axis->notify = cursor_axis; wl_signal_add(&pointer->events.axis, axis); track_input_listener(bundle, axis); }
		if (frame) { frame->notify = cursor_frame; wl_signal_add(&pointer->events.frame, frame); track_input_listener(bundle, frame); }
		g_server->seat_capabilities |= WL_SEAT_CAPABILITY_POINTER;
	}
	wlr_seat_set_capabilities(g_server->seat, g_server->seat_capabilities);
	if (getenv("BLUFF_DEBUG"))
		fprintf(stderr, "BLUFF-WM: seat capabilities keyboard=%s pointer=%s\n",
			g_server->seat_capabilities & WL_SEAT_CAPABILITY_KEYBOARD ? "yes" : "no",
			g_server->seat_capabilities & WL_SEAT_CAPABILITY_POINTER ? "yes" : "no");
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
	view->scene = wlr_scene_surface_create(g_server->window_layer,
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

static void xwayland_ready_notify(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, xwayland_ready);
	(void)data;
	fprintf(stderr, "BLUFF-WM: XWayland ready on %s\n",
		server->xwayland->display_name);
}
#endif

int bluff_compositor_run(void) {
	g_server = calloc(1, sizeof(*g_server));
	if (!g_server) return 1;
	if (!ui_init_font())
		fprintf(stderr, "BLUFF-WM: no scalable font found for overlay text; set BLUFF_FONT\n");
	g_server->display = wl_display_create();
	if (!g_server->display) { free(g_server); g_server = NULL; return 2; }
	struct wl_event_loop *event_loop = wl_display_get_event_loop(g_server->display);
	if (!wl_event_loop_add_signal(event_loop, SIGINT, terminate_on_signal, g_server) ||
			!wl_event_loop_add_signal(event_loop, SIGTERM, terminate_on_signal, g_server) ||
			!wl_event_loop_add_signal(event_loop, SIGCHLD, reap_children_on_signal, g_server)) {
		fprintf(stderr, "BLUFF-WM: failed to register shutdown signal handlers\n");
		wl_display_destroy(g_server->display);
		free(g_server);
		g_server = NULL;
		return 2;
	}
	const char *nested_session = getenv("BLUFF_NESTED_MODE");
	if (nested_session && strcmp(nested_session, "1") == 0 &&
			!start_private_dbus_session(g_server)) {
		fprintf(stderr,
			"BLUFF-WM: could not start a private D-Bus session; nested apps will not use host D-Bus activation\n");
	}
	g_server->active_workspace = 0;
	const char *show_cheatsheet = getenv("BLUFF_SHOW_CHEATSHEET_ON_STARTUP");
	g_server->cheatsheet_active =
		!show_cheatsheet || strcmp(show_cheatsheet, "0") != 0;
	g_server->outer_gap = configured_gap("BLUFF_OUTER_GAP");
	g_server->inner_gap = configured_gap("BLUFF_INNER_GAP");
	const char *focus_follows_pointer = getenv("BLUFF_FOCUS_FOLLOWS_POINTER");
	g_server->focus_follows_pointer =
		!focus_follows_pointer || strcmp(focus_follows_pointer, "0") != 0;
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
	if (!g_server->scene) return 5;
	g_server->background_layer = wlr_scene_tree_create(&g_server->scene->tree);
	g_server->bottom_layer = wlr_scene_tree_create(&g_server->scene->tree);
	g_server->window_layer = wlr_scene_tree_create(&g_server->scene->tree);
	g_server->top_layer = wlr_scene_tree_create(&g_server->scene->tree);
	g_server->overlay_layer = wlr_scene_tree_create(&g_server->scene->tree);
	if (!g_server->background_layer || !g_server->bottom_layer ||
			!g_server->window_layer || !g_server->top_layer ||
			!g_server->overlay_layer) {
		fprintf(stderr, "BLUFF-WM: failed to create scene layers\n");
		return 5;
	}
	g_server->output_layout = wlr_output_layout_create(
#if BLUFF_WLROOTS_020
		g_server->display
#endif
	);
	g_server->scene_layout = wlr_scene_attach_output_layout(g_server->scene, g_server->output_layout);
	g_server->seat = wlr_seat_create(g_server->display, "seat0");
	if (!wlr_data_device_manager_create(g_server->display) ||
			!wlr_primary_selection_v1_device_manager_create(g_server->display)) {
		fprintf(stderr, "BLUFF-WM: failed to initialize clipboard protocols\n");
		return 5;
	}
	g_server->cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(g_server->cursor, g_server->output_layout);
	g_server->cursor_manager = wlr_xcursor_manager_create(NULL, 24);
	wlr_xcursor_manager_load(g_server->cursor_manager, 1);

	g_server->xdg_shell = wlr_xdg_shell_create(g_server->display, 6);
	g_server->layer_shell = wlr_layer_shell_v1_create(g_server->display, 4);
	if (!g_server->xdg_shell || !g_server->layer_shell) {
		fprintf(stderr, "BLUFF-WM: failed to initialize Wayland shell protocols\n");
		return 5;
	}
	g_server->new_output.notify = handle_new_output;
	wl_signal_add(&g_server->backend->events.new_output, &g_server->new_output);
	g_server->new_xdg_surface.notify = handle_new_xdg_toplevel;
	wl_signal_add(&g_server->xdg_shell->events.new_toplevel, &g_server->new_xdg_surface);
	g_server->new_layer_surface.notify = handle_new_layer_surface;
	wl_signal_add(&g_server->layer_shell->events.new_surface,
		&g_server->new_layer_surface);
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
	const char *nested_mode = getenv("BLUFF_NESTED_MODE");
	if (!nested_mode || strcmp(nested_mode, "1") != 0) {
		g_server->xwayland = wlr_xwayland_create(g_server->display,
			g_server->compositor, false);
		if (g_server->xwayland) {
			wlr_xwayland_set_seat(g_server->xwayland, g_server->seat);
			g_server->xwayland_ready.notify = xwayland_ready_notify;
			wl_signal_add(&g_server->xwayland->events.ready,
				&g_server->xwayland_ready);
			g_server->new_xwayland_surface.notify = xwayland_new_surface;
			wl_signal_add(&g_server->xwayland->events.new_surface,
				&g_server->new_xwayland_surface);
		} else {
			fprintf(stderr, "BLUFF-WM: XWayland unavailable; X11 applications cannot launch\n");
		}
	}
#endif

	const char *socket = wl_display_add_socket_auto(g_server->display);
	if (!socket) return 5;
	if (snprintf(g_server->wayland_socket, sizeof(g_server->wayland_socket),
			"%s", socket) >= (int)sizeof(g_server->wayland_socket) ||
			setenv("WAYLAND_DISPLAY", g_server->wayland_socket, 1) != 0) {
		fprintf(stderr, "BLUFF-WM: failed to publish Wayland socket: %s\n", strerror(errno));
		return 5;
	}
	fprintf(stderr, "BLUFF-WM: WAYLAND_DISPLAY=%s\n", socket);
	if (!wlr_backend_start(g_server->backend)) return 6;
	const char *autostart_count = getenv("BLUFF_AUTOSTART_COUNT");
	if (autostart_count && autostart_count[0]) {
		char *end = NULL;
		errno = 0;
		unsigned long count = strtoul(autostart_count, &end, 10);
		if (errno != 0 || end == autostart_count || *end != '\0' || count > 128) {
			fprintf(stderr, "BLUFF-WM: invalid autostart command count\n");
		} else {
			for (unsigned long i = 0; i < count; i++) {
				char name[64];
				snprintf(name, sizeof(name), "BLUFF_AUTOSTART_%lu", i);
				const char *command = getenv(name);
				if (command && command[0]) spawn_command("autostart", command);
			}
		}
	}
	wl_display_run(g_server->display);
	terminate_child_process_groups(g_server);
	wl_display_destroy_clients(g_server->display);
	wl_list_remove(&g_server->new_xdg_surface.link);
	wl_list_remove(&g_server->new_layer_surface.link);
	wl_list_remove(&g_server->request_cursor.link);
	wl_list_remove(&g_server->cursor_motion.link);
	wl_list_remove(&g_server->cursor_motion_absolute.link);
	wl_list_remove(&g_server->cursor_button.link);
	wl_list_remove(&g_server->cursor_axis.link);
	wl_list_remove(&g_server->cursor_frame.link);
#if BLUFF_FEATURE_XWAYLAND
	if (g_server->xwayland) {
		wl_list_remove(&g_server->new_xwayland_surface.link);
		wl_list_remove(&g_server->xwayland_ready.link);
		wlr_xwayland_destroy(g_server->xwayland);
	}
#endif
	wl_list_remove(&g_server->new_output.link);
	wl_list_remove(&g_server->new_input.link);
	wlr_backend_destroy(g_server->backend);
	wlr_seat_destroy(g_server->seat);
	g_server->seat = NULL;
	wl_display_destroy(g_server->display);
	ui_font_cleanup();
	wlr_cursor_destroy(g_server->cursor);
	wlr_xcursor_manager_destroy(g_server->cursor_manager);
	free(g_server);
	g_server = NULL;
	return 0;
}
