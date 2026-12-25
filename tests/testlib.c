/*
 * Copyright (C) 2020 Purism SPC
 *               2025-2026 Phosh.mobi e.V.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */

#include "testlib.h"
#include "server-private.h"
#include <wayland-client.h>

#include <cairo.h>
#include <errno.h>
#include <sys/mman.h>

struct task_data {
  PhocTestClientFunc   func;
  PhocTestOutputConfig output_config;
  gpointer data;
};


static bool
abgr_to_argb (PhocTestBuffer *buffer)
{
  g_assert_true (buffer->format == WL_SHM_FORMAT_ABGR8888 ||
                 buffer->format == WL_SHM_FORMAT_XBGR8888);
  guint8 *data = buffer->shm_data;

  for (int i = 0; i < buffer->height * buffer->stride; i += 4) {
    guint32 *px = (guint32 *)(data + i);
    guint8 r, g, b, a;

    a = (*px >> 24) & 0xFF;
    b = (*px >> 16) & 0xFF;
    g = (*px >> 8) & 0xFF;
    r = *px & 0xFF;
    *px = (a << 24) | (r << 16) | (g << 8) | b;
  }

  switch (buffer->format) {
  case WL_SHM_FORMAT_ABGR8888:
    buffer->format = WL_SHM_FORMAT_ARGB8888;
    break;
  case WL_SHM_FORMAT_XBGR8888:
    buffer->format = WL_SHM_FORMAT_XRGB8888;
    break;
  default:
    g_assert_not_reached ();
  }
  return true;
}


static void
buffer_to_argb (PhocTestBuffer *buffer)
{
  switch (buffer->format) {
  case WL_SHM_FORMAT_XRGB8888:
  case WL_SHM_FORMAT_ARGB8888:
    break;
  case WL_SHM_FORMAT_XBGR8888:
  case WL_SHM_FORMAT_ABGR8888:
    abgr_to_argb (buffer);
    break;
  default:
    g_assert_not_reached ();
  }
}


static void
screencopy_frame_handle_buffer (void                            *data,
                                struct zwlr_screencopy_frame_v1 *handle,
                                uint32_t                         format,
                                uint32_t                         width,
                                uint32_t                         height,
                                uint32_t                         stride)
{
  PhocTestScreencopyFrame *frame = data;
  gboolean success;

  success = phoc_test_client_create_shm_buffer (frame->globals,
                                                &frame->buffer,
                                                width,
                                                height,
                                                format);
  g_assert_true (success);
  zwlr_screencopy_frame_v1_copy (handle, frame->buffer.wl_buffer);
}


static void
screencopy_frame_handle_flags (void *data, struct zwlr_screencopy_frame_v1 *handle, uint32_t flags)
{
  PhocTestScreencopyFrame *frame = data;

  frame->flags = flags;
}


static void
screencopy_frame_handle_ready (void *data, struct zwlr_screencopy_frame_v1 *handle,
                               uint32_t tv_sec_hi, uint32_t tv_sec_lo,
                               uint32_t tv_nsec)
{
  PhocTestScreencopyFrame *frame = data;

  frame->done = TRUE;
}


G_NORETURN
static void
screencopy_frame_handle_failed (void *data, struct zwlr_screencopy_frame_v1 *frame)
{
  g_assert_not_reached ();
}


static const struct zwlr_screencopy_frame_v1_listener screencopy_frame_listener = {
  .buffer = screencopy_frame_handle_buffer,
  .flags = screencopy_frame_handle_flags,
  .ready = screencopy_frame_handle_ready,
  .failed = screencopy_frame_handle_failed,
};


static void
shm_format (void *data, struct wl_shm *wl_shm, guint32 format)
{
  PhocTestClientGlobals *globals = data;

  g_ptr_array_add (globals->formats, GUINT_TO_POINTER (format));
}


static void
buffer_release (void *data, struct wl_buffer *buffer)
{
  /* TBD */
}


struct wl_shm_listener shm_listener = {
  shm_format,
};


static const struct wl_buffer_listener buffer_listener = {
  buffer_release,
};


static void
output_handle_geometry (void *data, struct wl_output *wl_output,
                        int32_t x, int32_t y, int32_t physical_width, int32_t physical_height,
                        int32_t subpixel, const char *make, const char *model,
                        int32_t transform)
{
  /* TBD */
}


static void
output_handle_mode (void *data, struct wl_output *wl_output,
                    uint32_t flags, int32_t width, int32_t height, int32_t refresh)
{
  PhocTestClientGlobals *globals = data;
  PhocTestOutputConfig output_config = globals->output_config;

  if ((flags & WL_OUTPUT_MODE_CURRENT) != 0) {
    /* Output must have the configure mode */
    g_assert_cmpint (width, ==, output_config.width);
    g_assert_cmpint (height, ==, output_config.height);
    globals->output.width = width;
    globals->output.height = height;
  }
}


static void
output_handle_done (void *data, struct wl_output *wl_output)
{
  /* TBD */
}


static void
output_handle_scale (void *data, struct wl_output *wl_output,
                     int32_t scale)
{
  PhocTestClientGlobals *globals = data;
  PhocTestOutputConfig output_config = globals->output_config;

  g_assert_cmpint (scale, ==, ceil (output_config.scale));
}


static const struct wl_output_listener output_listener = {
  .geometry = output_handle_geometry,
  .mode = output_handle_mode,
  .done = output_handle_done,
  .scale = output_handle_scale,
};


static void
xdg_wm_base_ping (void *data, struct xdg_wm_base *shell, uint32_t serial)
{
  xdg_wm_base_pong (shell, serial);
}


static const struct xdg_wm_base_listener wm_base_listener = {
  xdg_wm_base_ping,
};


static void
wlr_foreign_toplevel_handle_title (void                                   *data,
                                   struct zwlr_foreign_toplevel_handle_v1 *handle,
                                   const char                             *title)
{
  PhocTestWlrForeignToplevel *toplevel = data;
  g_set_str (&toplevel->title, title);
  g_debug ("Got toplevel's title: %p %s", toplevel, title);
}


static void
wlr_foreign_toplevel_handle_app_id (void                                   *data,
                                    struct zwlr_foreign_toplevel_handle_v1 *handle,
                                    const char                             *app_id)
{
}


static void
wlr_foreign_toplevel_handle_output_enter (void                                   *data,
                                          struct zwlr_foreign_toplevel_handle_v1 *handle,
                                          struct wl_output                       *output)
{
}


static void
wlr_foreign_toplevel_handle_output_leave (void                                   *data,
                                          struct zwlr_foreign_toplevel_handle_v1 *handle,
                                          struct wl_output                       *output)
{
}


static void
wlr_foreign_toplevel_handle_state (void                                   *data,
                                   struct zwlr_foreign_toplevel_handle_v1 *handle,
                                   struct wl_array                        *state)
{
}


static void
wlr_foreign_toplevel_handle_done (void                                   *data,
                                  struct zwlr_foreign_toplevel_handle_v1 *handle)
{
}


static void
wlr_foreign_toplevel_handle_closed (void                                   *data,
                                    struct zwlr_foreign_toplevel_handle_v1 *handle)
{
  PhocTestWlrForeignToplevel *toplevel = data;
  PhocTestClientGlobals *globals = toplevel->globals;
  globals->wlr_foreign_toplevels = g_slist_remove (globals->wlr_foreign_toplevels, toplevel);

  g_clear_pointer (&toplevel->handle, zwlr_foreign_toplevel_handle_v1_destroy);
  g_free (toplevel->title);
  g_free (toplevel);
}


static const struct zwlr_foreign_toplevel_handle_v1_listener foreign_toplevel_handle_listener = {
  .title = wlr_foreign_toplevel_handle_title,
  .app_id = wlr_foreign_toplevel_handle_app_id,
  .output_enter = wlr_foreign_toplevel_handle_output_enter,
  .output_leave = wlr_foreign_toplevel_handle_output_leave,
  .state = wlr_foreign_toplevel_handle_state,
  .done = wlr_foreign_toplevel_handle_done,
  .closed = wlr_foreign_toplevel_handle_closed,
  .parent = NULL
};


static void
wlr_foreign_toplevel_manager_handle_toplevel (void                                    *data,
                                              struct zwlr_foreign_toplevel_manager_v1 *manager,
                                              struct zwlr_foreign_toplevel_handle_v1  *handle)
{
  PhocTestClientGlobals *globals = data;

  PhocTestWlrForeignToplevel *toplevel = g_new0 (PhocTestWlrForeignToplevel, 1);
  toplevel->handle = handle;
  toplevel->globals = globals;
  globals->wlr_foreign_toplevels = g_slist_append (globals->wlr_foreign_toplevels, toplevel);
  zwlr_foreign_toplevel_handle_v1_add_listener (handle, &foreign_toplevel_handle_listener,
                                                toplevel);
  g_debug ("New toplevel: %p", toplevel);
}


static void
wlr_foreign_toplevel_manager_handle_finished (void                                    *data,
                                              struct zwlr_foreign_toplevel_manager_v1 *handle)
{
  g_debug ("wlr_foreign_toplevel_manager_finished");
}


static const struct zwlr_foreign_toplevel_manager_v1_listener foreign_toplevel_manager_listener = {
  wlr_foreign_toplevel_manager_handle_toplevel,
  wlr_foreign_toplevel_manager_handle_finished
};


static void
phoc_test_ext_foreign_toplevel_free (PhocTestExtForeignToplevel *toplevel)
{
  g_clear_pointer (&toplevel->handle, ext_foreign_toplevel_handle_v1_destroy);
  g_free (toplevel->title);
  g_free (toplevel->identifier);
  g_free (toplevel);
}


static void
ext_foreign_toplevel_handle_closed (void                                  *data,
                                    struct ext_foreign_toplevel_handle_v1 *handle)
{
  PhocTestExtForeignToplevel *toplevel = data;
  PhocTestClientGlobals *globals = toplevel->globals;

  globals->ext_foreign_toplevels = g_slist_remove (globals->ext_foreign_toplevels, toplevel);
  phoc_test_ext_foreign_toplevel_free (toplevel);
}


static void
ext_foreign_toplevel_handle_done (void                                  *data,
                                  struct ext_foreign_toplevel_handle_v1 *handle)
{
}


static void
ext_foreign_toplevel_handle_title (void                                  *data,
                                   struct ext_foreign_toplevel_handle_v1 *handle,
                                   const char                            *title)
{
  PhocTestExtForeignToplevel *toplevel = data;

  g_set_str (&toplevel->title, title);
  g_debug ("Got ext toplevel's title: %p %s", toplevel, title);
}


static void
ext_foreign_toplevel_handle_app_id (void                                  *data,
                                    struct ext_foreign_toplevel_handle_v1 *handle,
                                    const char                            *app_id)
{
}


static void
ext_foreign_toplevel_handle_identifier (void                                  *data,
                                        struct ext_foreign_toplevel_handle_v1 *handle,
                                        const char                            *identifier)
{
  PhocTestExtForeignToplevel *toplevel = data;

  g_set_str (&toplevel->identifier, identifier);
}


static const struct ext_foreign_toplevel_handle_v1_listener ext_foreign_toplevel_handle_listener = {
  .closed = ext_foreign_toplevel_handle_closed,
  .done = ext_foreign_toplevel_handle_done,
  .title = ext_foreign_toplevel_handle_title,
  .app_id = ext_foreign_toplevel_handle_app_id,
  .identifier = ext_foreign_toplevel_handle_identifier,
};


static void
ext_foreign_toplevel_list_handle_toplevel (void                                  *data,
                                           struct ext_foreign_toplevel_list_v1   *list,
                                           struct ext_foreign_toplevel_handle_v1 *handle)
{
  PhocTestClientGlobals *globals = data;
  PhocTestExtForeignToplevel *toplevel = g_new0 (PhocTestExtForeignToplevel, 1);

  toplevel->handle = handle;
  toplevel->globals = globals;
  globals->ext_foreign_toplevels = g_slist_append (globals->ext_foreign_toplevels, toplevel);
  ext_foreign_toplevel_handle_v1_add_listener (handle, &ext_foreign_toplevel_handle_listener,
                                               toplevel);
  g_debug ("New ext toplevel: %p", toplevel);
}


static void
ext_foreign_toplevel_list_handle_finished (void                                *data,
                                           struct ext_foreign_toplevel_list_v1 *list)
{
  g_debug ("ext_foreign_toplevel_list_finished");
}


static const struct ext_foreign_toplevel_list_v1_listener ext_foreign_toplevel_list_listener = {
  .toplevel = ext_foreign_toplevel_list_handle_toplevel,
  .finished = ext_foreign_toplevel_list_handle_finished,
};


static void
registry_handle_global (void               *data,
                        struct wl_registry *registry,
                        uint32_t            name,
                        const char         *interface,
                        uint32_t            version)
{
  PhocTestClientGlobals *globals = data;

  if (!g_strcmp0 (interface, wl_compositor_interface.name)) {
    globals->compositor = wl_registry_bind (registry, name, &wl_compositor_interface, 4);
  } else if (!g_strcmp0 (interface, wl_shm_interface.name)) {
    globals->shm = wl_registry_bind (registry, name, &wl_shm_interface, 1);
    wl_shm_add_listener (globals->shm, &shm_listener, globals);
  } else if (!g_strcmp0 (interface, wl_seat_interface.name)) {
    globals->seat = wl_registry_bind (registry, name, &wl_seat_interface, 1);
  } else if (!g_strcmp0 (interface, zwp_input_method_manager_v2_interface.name)) {
    globals->input_method_manager = wl_registry_bind (registry, name,
                                                      &zwp_input_method_manager_v2_interface, 1);
  } else if (!g_strcmp0 (interface, wl_output_interface.name)) {
    /* TODO: only one output atm */
    g_assert_null (globals->output.output);
    globals->output.output = wl_registry_bind (registry, name,
                                               &wl_output_interface, 3);
    wl_output_add_listener (globals->output.output, &output_listener, globals);
  } else if (!g_strcmp0 (interface, xdg_wm_base_interface.name)) {
    globals->xdg_shell = wl_registry_bind (registry, name,
                                           &xdg_wm_base_interface, 3);
    xdg_wm_base_add_listener (globals->xdg_shell, &wm_base_listener, NULL);
  } else if (!g_strcmp0 (interface, zwlr_layer_shell_v1_interface.name)) {
    globals->layer_shell = wl_registry_bind (registry, name,
                                             &zwlr_layer_shell_v1_interface, 2);
  } else if (!g_strcmp0 (interface, zwlr_screencopy_manager_v1_interface.name)) {
    globals->screencopy_manager = wl_registry_bind (registry, name,
                                                    &zwlr_screencopy_manager_v1_interface, 1);
  } else if (!g_strcmp0 (interface, zwlr_foreign_toplevel_manager_v1_interface.name)) {
    globals->foreign_toplevel_manager = wl_registry_bind (registry, name,
                                                          &
                                                          zwlr_foreign_toplevel_manager_v1_interface,
                                                          2);
    zwlr_foreign_toplevel_manager_v1_add_listener (globals->foreign_toplevel_manager,
                                                   &foreign_toplevel_manager_listener, globals);
  } else if (!g_strcmp0 (interface, phosh_private_interface.name)) {
    globals->phosh = wl_registry_bind (registry, name, &phosh_private_interface,
                                       MIN (version, (uint32_t)phosh_private_interface.version));
  } else if (!g_strcmp0 (interface, gtk_shell1_interface.name)) {
    globals->gtk_shell1 = wl_registry_bind (registry, name, &gtk_shell1_interface, 3);
  } else if (!g_strcmp0 (interface, zphoc_layer_shell_effects_v1_interface.name)) {
    globals->layer_shell_effects = wl_registry_bind (registry, name,
                                                     &zphoc_layer_shell_effects_v1_interface, 3);
  } else if (!g_strcmp0 (interface, zxdg_decoration_manager_v1_interface.name)) {
    globals->decoration_manager = wl_registry_bind (registry, name,
                                                    &zxdg_decoration_manager_v1_interface, 1);
  } else if (!g_strcmp0 (interface, xx_cutouts_manager_v1_interface.name)) {
    globals->cutouts_manager = wl_registry_bind (registry, name,
                                                 &xx_cutouts_manager_v1_interface, 1);
  } else if (!g_strcmp0 (interface, ext_foreign_toplevel_list_v1_interface.name)) {
    globals->ext_toplevel_list = wl_registry_bind (registry, name,
                                                   &ext_foreign_toplevel_list_v1_interface, 1);
    ext_foreign_toplevel_list_v1_add_listener (globals->ext_toplevel_list,
                                               &ext_foreign_toplevel_list_listener, globals);
  } else if (!g_strcmp0 (interface, phoc_foreign_toplevel_pidfd_manager_v1_interface.name)) {
    globals->toplevel_pidfd_manager = wl_registry_bind (registry, name,
                                                        &phoc_foreign_toplevel_pidfd_manager_v1_interface,
                                                        1);
  } else if (!g_strcmp0 (interface, phoc_foreign_toplevel_identifier_manager_v1_interface.name)) {
    globals->toplevel_identifier_manager =
      wl_registry_bind (registry, name, &phoc_foreign_toplevel_identifier_manager_v1_interface, 1);
  }
}


static void
registry_handle_global_remove (void               *data,
                               struct wl_registry *registry,
                               uint32_t            name)
{
  // This space is intentionally left blank
}


static const struct wl_registry_listener registry_listener = {
  .global = registry_handle_global,
  .global_remove = registry_handle_global_remove,
};


static void
wl_client_run (GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
  struct wl_registry *registry;
  gboolean success = FALSE;
  struct task_data *td = data;
  PhocTestClientGlobals globals = {
    .output_config = td->output_config,
    .display = wl_display_connect (NULL),
    .formats = g_ptr_array_new (),
  };

  g_assert_nonnull (globals.display);
  registry = wl_display_get_registry (globals.display);
  wl_registry_add_listener (registry, &registry_listener, &globals);
  wl_display_dispatch (globals.display);
  wl_display_roundtrip (globals.display);
  g_assert_nonnull (globals.compositor);
  g_assert_nonnull (globals.layer_shell);
  g_assert_nonnull (globals.shm);
  g_assert_nonnull (globals.xdg_shell);
  g_assert_nonnull (globals.gtk_shell1);

  g_assert (g_ptr_array_find (globals.formats, GINT_TO_POINTER (WL_SHM_FORMAT_XRGB8888), NULL));

  if (td->func)
    success = (td->func)(&globals, td->data);
  else
    success = TRUE;

  g_clear_pointer (&globals.toplevel_identifier_manager,
                   phoc_foreign_toplevel_identifier_manager_v1_destroy);
  g_clear_pointer (&globals.toplevel_pidfd_manager, phoc_foreign_toplevel_pidfd_manager_v1_destroy);
  g_clear_pointer (&globals.ext_toplevel_list, ext_foreign_toplevel_list_v1_destroy);
  g_slist_free_full (g_steal_pointer (&globals.ext_foreign_toplevels),
                     (GDestroyNotify)phoc_test_ext_foreign_toplevel_free);
  g_clear_pointer (&globals.cutouts_manager, xx_cutouts_manager_v1_destroy);
  g_clear_pointer (&globals.input_method_manager, zwp_input_method_manager_v2_destroy);
  g_clear_pointer (&globals.seat, wl_seat_destroy);
  g_clear_pointer (&globals.decoration_manager, zxdg_decoration_manager_v1_destroy);
  wl_proxy_destroy ((struct wl_proxy *)globals.gtk_shell1);
  wl_proxy_destroy ((struct wl_proxy *)globals.phosh);
  g_clear_pointer (&globals.foreign_toplevel_manager, zwlr_foreign_toplevel_manager_v1_destroy);
  g_clear_pointer (&globals.screencopy_manager, zwlr_screencopy_manager_v1_destroy);
  g_clear_pointer (&globals.layer_shell_effects, zphoc_layer_shell_effects_v1_destroy);
  g_clear_pointer (&globals.layer_shell, zwlr_layer_shell_v1_destroy);
  wl_proxy_destroy ((struct wl_proxy *)globals.xdg_shell);
  g_clear_pointer (&globals.shm, wl_shm_destroy);
  g_clear_pointer (&globals.compositor, wl_compositor_destroy);
  g_clear_pointer (&globals.output.output, wl_output_destroy);
  g_clear_pointer (&globals.formats, g_ptr_array_unref);

  wl_registry_destroy (registry);

  g_clear_pointer (&globals.display, wl_display_disconnect);

  g_task_return_boolean (task, success);
}


static void
on_wl_client_finish (GObject *source, GAsyncResult *res, gpointer data)
{
  GMainLoop *loop = data;
  gboolean success;
  g_autoptr (GError) err = NULL;

  g_assert_true (g_task_is_valid (res, source));
  success = g_task_propagate_boolean (G_TASK (res), &err);

  /* Client ran successfully */
  g_assert_true (success);
  g_main_loop_quit (loop);
}


G_NORETURN static void
on_timer_expired (gpointer unused)
{
  /* Compositor did not quit in time */
  g_assert_not_reached ();
}


static PhocConfig *
build_compositor_config (PhocTestClientIface *iface)
{
  PhocConfig *config;
  PhocTestOutputConfig *output_config;
  g_autofree char *config_str = NULL;
  const char *transform;

  g_assert (iface);
  output_config = &iface->output_config;

  if (!output_config->width)
    output_config->width = 1024;
  if (!output_config->height)
    output_config->height = 768;

  if (G_APPROX_VALUE (output_config->scale, 0.0, FLT_EPSILON))
    output_config->scale = 1.0;

  transform = phoc_utils_transform_to_str (output_config->transform);

  config_str = g_strdup_printf (
    "[core]\n"
    "xwayland=false\n"
    "\n"
    "[output:*%%*%%*]\n"
    "mode=%dx%d\n"
    "scale=%.2f\n"
    "rotate=%s\n",
    iface->output_config.width,
    iface->output_config.height,
    iface->output_config.scale,
    transform);

  config = phoc_config_new_from_data (config_str);
  config->xwayland = iface->xwayland;

  return config;
}

/**
 * phoc_test_client_run:
 * @timeout: Abort test after timeout seconds
 * @iface: Test client interface
 * @data: Data passed verbatim to the test and prepare functions
 *
 * Run `func` from the test client iface in a Wayland client
 * configured by the other parameters in the test client iface.
 *
 * The test function is expected to return %TRUE on success and %FALSE
 * otherwise.
 */
void
phoc_test_client_run (int timeout, PhocTestClientIface *iface, gpointer data)
{
  guint timeout_id;
  PhocConfig *config;
  struct task_data td = { .data = data };
  g_autoptr (PhocServer) server = phoc_server_get_default ();
  g_autoptr (GMainLoop) loop = g_main_loop_new (NULL, FALSE);
  g_autoptr (GTask) wl_client_task = g_task_new (NULL, NULL, on_wl_client_finish, loop);

  config = build_compositor_config (iface);
  if (!config)
    config = phoc_config_new_from_file (TEST_PHOC_INI);

  phoc_server_set_debug_flags (server, iface->debug_flags);
  phoc_server_set_compatibles (server, iface->compatibles);
  g_assert_true (PHOC_IS_SERVER (server));
  g_assert_true (config);
  g_assert_true (phoc_server_setup (server, config, NULL, loop, PHOC_SERVER_FLAG_NONE));
  if (iface && iface->server_prepare)
    g_assert_true (iface->server_prepare (server, data));

  if (iface) {
    td.func = iface->client_run;
    td.output_config = iface->output_config;
  }
  g_task_set_task_data (wl_client_task, &td, NULL);
  g_task_run_in_thread (wl_client_task, wl_client_run);
  timeout_id = g_timeout_add_seconds_once (timeout, on_timer_expired, NULL);
  g_main_loop_run (loop);
  g_source_remove (timeout_id);
}


static int
create_anon_file (off_t size)
{
  char template[] = "/tmp/phoctest-shared-XXXXXX";
  int fd;
  int ret;

  fd = mkstemp (template);
  g_assert_cmpint (fd, >=, 0);

  do {
    errno = 0;
    ret = ftruncate (fd, size);
  } while (errno == EINTR);
  g_assert_cmpint (ret, ==, 0);
  unlink (template);
  return fd;
}

/**
 * phoc_test_client_create_shm_buffer:
 *
 * Create a shm buffer, this assumes RGBA8888
 */
gboolean
phoc_test_client_create_shm_buffer (PhocTestClientGlobals *globals,
                                    PhocTestBuffer *buffer,
                                    int width, int height, guint32 format)
{
  struct wl_shm_pool *pool;
  int fd, size;
  void *data;

  g_assert (globals->shm);
  buffer->stride = width * 4;
  buffer->width = width;
  buffer->height = height;
  buffer->format = format;
  size = buffer->stride * height;

  fd = create_anon_file (size);
  g_assert_cmpint (fd, >=, 0);

  data = mmap (NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  g_assert (data != MAP_FAILED);

  pool = wl_shm_create_pool (globals->shm, fd, size);
  buffer->wl_buffer = wl_shm_pool_create_buffer (pool, 0,
                                                 width, height,
                                                 buffer->stride, format);
  wl_buffer_add_listener (buffer->wl_buffer, &buffer_listener, buffer);
  wl_shm_pool_destroy (pool);
  close (fd);

  buffer->shm_data = data;

  return TRUE;
}

static int
wlr_foreign_toplevel_compare (gconstpointer data, gconstpointer title)
{
  const PhocTestWlrForeignToplevel *toplevel = data;
  return g_strcmp0 (toplevel->title, title);
}

/**
 * phoc_test_client_get_wlr_foreign_toplevel_handle:
 *
 * Get the `PhocTestWlrForeignToplevel` for a toplevel with the given title
 * using the wlr_foreign_toplevel_management protocol.
 *
 * Returns: (transfer none): The toplevel's handle, or NULL if it doesn't exist.
 */
PhocTestWlrForeignToplevel *
phoc_test_client_get_wlr_foreign_toplevel_handle (PhocTestClientGlobals *globals,
                                                  const char            *title)
{
  GSList *list = g_slist_find_custom (globals->wlr_foreign_toplevels,
                                      title,
                                      wlr_foreign_toplevel_compare);
  if (!list || !list->data)
    return NULL;

  return list->data;
}

static int
ext_foreign_toplevel_compare (gconstpointer data, gconstpointer title)
{
  const PhocTestExtForeignToplevel *toplevel = data;
  return g_strcmp0 (toplevel->title, title);
}

/**
 * phoc_test_client_get_ext_foreign_toplevel_handle:
 *
 * Get the PhocTestExtForeignToplevel for a toplevel with the given title
 * using the ext_foreign_toplevel_list protocol.
 *
 * Returns: (transfer none): The toplevel's handle, or NULL if it doesn't exist.
 */
PhocTestExtForeignToplevel *
phoc_test_client_get_ext_foreign_toplevel_handle (PhocTestClientGlobals *globals,
                                                  const char            *title)
{
  GSList *list = g_slist_find_custom (globals->ext_foreign_toplevels, title,
                                      ext_foreign_toplevel_compare);
  if (!list || !list->data)
    return NULL;

  return list->data;
}

/**
 * phoc_test_client_capture_frame:
 *
 * Capture the given wlr_screencopy_frame and return its screenshot buffer
 *
 * Returns: (transfer none): The screenshot buffer.
 */
PhocTestBuffer *
phoc_test_client_capture_frame (PhocTestClientGlobals           *globals,
                                PhocTestScreencopyFrame         *frame,
                                struct zwlr_screencopy_frame_v1 *handle)
{
  frame->globals = globals;
  g_assert_false (frame->done);

  zwlr_screencopy_frame_v1_add_listener (handle, &screencopy_frame_listener, frame);
  while (!frame->done && wl_display_dispatch (globals->display) != -1) {
  }
  g_assert_true (frame->done);

  /* Reverse captured buffer */
  if (frame->flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT) {
    guint32 height = frame->buffer.height;
    guint32 stride = frame->buffer.stride;
    guint8 *src = frame->buffer.shm_data;
    guint8 *dst = g_malloc0 (height * stride);

    for (guint i = 0, j = height - 1; i < height; i++, j--)
      memcpy ((dst + (i * stride)), (src + (j * stride)), stride);

    memcpy (src, dst, height * stride);
    frame->flags &= ~ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT;
    g_free (dst);
  }
  /* There shouldn't be any other flags left */
  g_assert_false (frame->flags);
  buffer_to_argb (&frame->buffer);

  frame->done = FALSE;

  return &frame->buffer;
}

/**
 * phoc_test_client_capture_output:
 *
 * Capture the given output and return its screenshot buffer
 *
 * Returns: (transfer none): The screenshot buffer.
 */
PhocTestBuffer *
phoc_test_client_capture_output (PhocTestClientGlobals *globals,
                                 PhocTestOutput        *output)
{
  struct zwlr_screencopy_frame_v1 *handle =
    zwlr_screencopy_manager_v1_capture_output (globals->screencopy_manager, FALSE, output->output);
  phoc_test_client_capture_frame (globals, &output->screenshot, handle);

  g_assert_cmpint (output->screenshot.buffer.width, ==, output->width);
  g_assert_cmpint (output->screenshot.buffer.height, ==, output->height);

  zwlr_screencopy_frame_v1_destroy (handle);
  return &output->screenshot.buffer;
}

/**
 * phoc_test_buffer_equal:
 *
 * Compare two buffers
 *
 * Returns: %TRUE if buffers have identical content, otherwise %FALSE
 */
gboolean
phoc_test_buffer_equal (PhocTestBuffer *buf1, PhocTestBuffer *buf2)
{
  guint8 *c1 = buf1->shm_data;
  guint8 *c2 = buf2->shm_data;

  g_assert_true (buf1->format == WL_SHM_FORMAT_XRGB8888
                 || buf1->format == WL_SHM_FORMAT_ARGB8888);
  g_assert_true (buf2->format == WL_SHM_FORMAT_XRGB8888
                 || buf2->format == WL_SHM_FORMAT_ARGB8888);

  if (buf1->width != buf2->width || buf1->height != buf2->height)
    return FALSE;

  for (guint y = 0; y < buf1->height; y++) {
    for (guint x = 0; x < buf1->width; x++) {
      // B
      if (c1[y * buf1->stride + x * 4 + 0] != c2[y * buf2->stride + x * 4 + 0])
        return FALSE;
      // G
      if (c1[y * buf1->stride + x * 4 + 1] != c2[y * buf2->stride + x * 4 + 1])
        return FALSE;
      // R
      if (c1[y * buf1->stride + x * 4 + 2] != c2[y * buf2->stride + x * 4 + 2])
        return FALSE;
      // A/X
      if (buf1->format == WL_SHM_FORMAT_ARGB8888 && buf2->format == WL_SHM_FORMAT_ARGB8888)
        if (c1[y * buf1->stride + x * 4 + 3] != c2[y * buf2->stride + x * 4 + 3])
          return FALSE;
      if (buf1->format == WL_SHM_FORMAT_ARGB8888 && buf2->format == WL_SHM_FORMAT_XRGB8888)
        if (c1[y * buf1->stride + x * 4 + 3] != 255)
          return FALSE;
      if (buf1->format == WL_SHM_FORMAT_XRGB8888 && buf2->format == WL_SHM_FORMAT_ARGB8888)
        if (c2[y * buf2->stride + x * 4 + 3] != 255)
          return FALSE;
    }
  }

  return TRUE;
}

/**
 * phoc_test_buffer_save:
 *
 * Save a buffer as png
 *
 * Returns: %TRUE if buffers was saved successfully, otherwise %FALSE
 */
gboolean
phoc_test_buffer_save (PhocTestBuffer *buffer, const char *filename)
{
  cairo_surface_t *surface;
  cairo_status_t status;

  g_assert_nonnull (buffer);
  g_assert_nonnull (filename);

  g_assert_true (buffer->format == WL_SHM_FORMAT_XRGB8888
                 || buffer->format == WL_SHM_FORMAT_ARGB8888);

  surface = cairo_image_surface_create_for_data ((guchar*)buffer->shm_data,
                                                 CAIRO_FORMAT_ARGB32,
                                                 buffer->width,
                                                 buffer->height,
                                                 buffer->stride);
  status = cairo_surface_write_to_png (surface, filename);
  g_assert_cmpint (status, ==, CAIRO_STATUS_SUCCESS);
  g_debug ("Saved buffer png %s", filename);

  cairo_surface_destroy (surface);
  return TRUE;
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (cairo_surface_t, cairo_surface_destroy)

gboolean
phoc_test_buffer_matches_screenshot (PhocTestBuffer *buffer, const char *filename)
{
  const char *msg;
  g_autoptr (cairo_surface_t) surface = cairo_image_surface_create_from_png (filename);
  cairo_format_t format;
  guint32 *l, *r;
  guint32 mask = 0xFFFFFFFF;
  int ret;

  g_assert_true (buffer->format == WL_SHM_FORMAT_XRGB8888
                 || buffer->format == WL_SHM_FORMAT_ARGB8888);

  switch (cairo_surface_status (surface)) {
  case CAIRO_STATUS_NO_MEMORY:
    msg = "no memory";
    break;
  case CAIRO_STATUS_FILE_NOT_FOUND:
    msg = "file not found";
    break;
  case CAIRO_STATUS_READ_ERROR:
    msg = "read error";
    break;
  case CAIRO_STATUS_PNG_ERROR:
    msg = "png error";
    break;
  default:
    msg = NULL;
  }

  if (msg)
    g_error ("Failed to load screenshot %s: %s", filename, msg);

  format = cairo_image_surface_get_format (surface);
  switch (format) {
  case CAIRO_FORMAT_RGB24:
    mask = 0x00FFFFFF;
    break;
  case CAIRO_FORMAT_ARGB32:
    mask = 0xFFFFFFFF;
    break;
  default:
    g_assert_not_reached ();
  }

  if (buffer->height != cairo_image_surface_get_height (surface) ||
      buffer->width != cairo_image_surface_get_width (surface) ||
      buffer->stride != cairo_image_surface_get_stride (surface)) {
    g_test_message ("Metadata mismatch for %s", filename);
    return FALSE;
  }

  l = (guint32*)buffer->shm_data;
  r = (guint32*)cairo_image_surface_get_data (surface);
  g_assert_nonnull (r);

  ret = TRUE;
  for (int i = 0; i < buffer->height * buffer->stride / 4; i++) {
    if ((l[i] & mask) != (r[i] & mask)) {
      g_test_message ("Mismatch: %d: 0x%x 0x%x for %s", i, l[i], r[i], filename);
      ret = FALSE;
    }
  }
  return ret;
}

void
phoc_test_buffer_free (PhocTestBuffer *buffer)
{
  g_assert_nonnull (buffer);

  if (buffer->wl_buffer == NULL)
    return;

  munmap (buffer->shm_data, buffer->stride * buffer->height);
  g_clear_pointer (&buffer->wl_buffer, wl_buffer_destroy);
  buffer->valid = FALSE;
}

#define DEFAULT_WIDTH  100
#define DEFAULT_HEIGHT 200

static void
xdg_toplevel_handle_configure (void *data, struct xdg_toplevel *xdg_toplevel,
                               int32_t width, int32_t height,
                               struct wl_array *states)
{
  PhocTestXdgToplevelSurface *xs = data;

  g_debug ("Configured %p, size: %dx%d", xdg_toplevel, width, height);
  g_assert_nonnull (xdg_toplevel);

  xs->width = width ?: DEFAULT_WIDTH;
  xs->height = height ?: DEFAULT_HEIGHT;
  xs->toplevel_configured = TRUE;
}

static void
xdg_surface_handle_configure (void *data, struct xdg_surface *xdg_surface, uint32_t serial)
{
  PhocTestXdgToplevelSurface *xs = data;

  g_debug ("Configured %p serial %d", xdg_surface, serial);
  if (xs->ack_configure.callback)
    (*xs->ack_configure.callback) (xs, xs->ack_configure.data);
  xdg_surface_ack_configure (xs->xdg_surface, serial);
  xs->configured = TRUE;
}

static const struct xdg_surface_listener xdg_surface_listener = {
  xdg_surface_handle_configure,
};

static void
xdg_toplevel_handle_close (void *data, struct xdg_toplevel *xdg_surface)
{
  /* TBD */
}

static const struct xdg_toplevel_listener xdg_toplevel_listener = {
  xdg_toplevel_handle_configure,
  xdg_toplevel_handle_close,
};

/**
 * phoc_test_xdg_toplevel_new:
 * @globals: The Wayland globals
 * @width: The desired surface width
 * @height: The desired surface height
 * @title: The desired title
 *
 * Creates a xdg toplevel with the given property for use in tests.
 * If width and/or height are 0, defaults will be used. Free with
 * `phoc_test_xdg_toplevel_free`.
 *
 * Returns: The toplevel surface
 */
PhocTestXdgToplevelSurface *
phoc_test_xdg_toplevel_new (PhocTestClientGlobals *globals,
                            guint32                width,
                            guint32                height,
                            const char            *title)
{
  PhocTestXdgToplevelSurface *xs = g_malloc0 (sizeof(PhocTestXdgToplevelSurface));

  xs->wl_surface = wl_compositor_create_surface (globals->compositor);
  g_assert_nonnull (xs->wl_surface);

  xs->xdg_surface = xdg_wm_base_get_xdg_surface (globals->xdg_shell, xs->wl_surface);
  g_assert_nonnull (xs->wl_surface);
  xdg_surface_add_listener (xs->xdg_surface,
                            &xdg_surface_listener, xs);
  xs->xdg_toplevel = xdg_surface_get_toplevel (xs->xdg_surface);
  g_assert_nonnull (xs->xdg_toplevel);
  xdg_toplevel_add_listener (xs->xdg_toplevel,
                             &xdg_toplevel_listener, xs);
  xdg_toplevel_set_min_size (xs->xdg_toplevel, width ?: DEFAULT_WIDTH, height ?: DEFAULT_HEIGHT);
  xs->title = g_strdup (title);
  if (xs->title)
    xdg_toplevel_set_title (xs->xdg_toplevel, xs->title);

  wl_surface_commit (xs->wl_surface);
  wl_display_dispatch (globals->display);
  wl_display_roundtrip (globals->display);

  g_assert_true (xs->configured);
  g_assert_true (xs->toplevel_configured);

  return xs;
}

/**
 * phoc_test_xdg_toplevel_new_with_buffer:
 * @globals: The Wayland globals
 * @width: The desired surface width
 * @height: The desired surface height
 * @title: The desired title
 * @color: The color to fill the surface with
 *
 * Creates a xdg toplevel with the given property for use in tests.
 * If width and/or height are 0, defaults will be used. Free with
 * `phoc_test_xdg_toplevel_free`.
 *
 * This functions also attaches a buffer with the given color.
 *
 * Returns: The toplevel surface
 */
PhocTestXdgToplevelSurface *
phoc_test_xdg_toplevel_new_with_buffer (PhocTestClientGlobals *globals,
                                        guint32                width,
                                        guint32                height,
                                        const char            *title,
                                        guint32                color)
{
  PhocTestXdgToplevelSurface *xs;

  xs = phoc_test_xdg_toplevel_new (globals, width, height, title);

  phoc_test_client_create_shm_buffer (globals, &xs->buffer, xs->width, xs->height,
                                      WL_SHM_FORMAT_XRGB8888);

  for (int i = 0; i < xs->width * xs->height * 4; i += 4)
    *(guint32*)(xs->buffer.shm_data + i) = color;

  wl_surface_attach (xs->wl_surface, xs->buffer.wl_buffer, 0, 0);
  wl_surface_damage (xs->wl_surface, 0, 0, xs->width, xs->height);
  wl_surface_commit (xs->wl_surface);
  wl_display_dispatch (globals->display);
  wl_display_roundtrip (globals->display);

  if (title) {
    xs->foreign_toplevel = phoc_test_client_get_wlr_foreign_toplevel_handle (globals, title);
    g_assert_true (xs->foreign_toplevel);
  }

  return xs;
}


void
phoc_test_xdg_toplevel_free (PhocTestXdgToplevelSurface *xs)
{
  phoc_test_xdg_toplevel_set_ack_configure_callback (xs, NULL, NULL, NULL);
  xdg_toplevel_destroy (xs->xdg_toplevel);
  xdg_surface_destroy (xs->xdg_surface);
  wl_surface_destroy (xs->wl_surface);
  phoc_test_buffer_free (&xs->buffer);
  g_free (xs->title);
  g_free (xs);
}

/**
 * phoc_test_xdg_toplevel_set_ack_configure_callback:
 * @xs: The toplevel
 * @callback: The callback
 * @data: The data to pass to the callback
 * @data_free_func: Callback to destroy `data`
 *
 * Add a callback to be called before sending the `ack_configure`.
 * If a callback is already present it will be replaced and the
 * `destroy_notify` handle invoked to free the data.
 */
void
phoc_test_xdg_toplevel_set_ack_configure_callback (PhocTestXdgToplevelSurface  *xs,
                                                   PhocXdgAckConfigureCallback  callback,
                                                   gpointer                     data,
                                                   GDestroyNotify               data_free_func)
{
  if (xs->ack_configure.data_free_func && xs->ack_configure.data)
    (*xs->ack_configure.data_free_func) (xs->ack_configure.data);

  xs->ack_configure.callback = callback;
  xs->ack_configure.data = data;
  xs->ack_configure.data_free_func = data_free_func;
}

void
phoc_test_xdg_update_buffer (PhocTestClientGlobals      *globals,
                             PhocTestXdgToplevelSurface *xs,
                             guint32                     color)
{
  PhocTestBuffer buffer;

  phoc_test_client_create_shm_buffer (globals, &buffer, xs->width, xs->height,
                                      WL_SHM_FORMAT_XRGB8888);

  for (int i = 0; i < xs->width * xs->height * 4; i += 4)
    *(guint32*)(buffer.shm_data + i) = color;

  wl_surface_attach (xs->wl_surface, buffer.wl_buffer, 0, 0);
  wl_surface_damage (xs->wl_surface, 0, 0, xs->width, xs->height);
  wl_surface_commit (xs->wl_surface);
  wl_display_dispatch (globals->display);
  wl_display_roundtrip (globals->display);

  phoc_test_buffer_free (&xs->buffer);
  xs->buffer = buffer;
}

/**
 * phoc_test_setup:
 * @fixture: Test fixture
 * @data: Data for test setup
 *
 * Sets up a test environment for the with compositor and access to DBus.
 * function is meant to be used with g_test_add().
 */
void
phoc_test_setup (PhocTestFixture *fixture, gconstpointer data)
{
  const char *display;
  g_autoptr (GError) err = NULL;

  fixture->bus = g_test_dbus_new (G_TEST_DBUS_NONE);

  /* Preserve X11 display for xvfb-run */
  display = g_getenv ("DISPLAY");

  g_test_dbus_up (fixture->bus);

  g_setenv ("NO_AT_BRIDGE", "1", TRUE);

  fixture->tmpdir = g_dir_make_tmp ("phoc-test-comp.XXXXXX", &err);
  g_assert_no_error (err);

  g_setenv ("XDG_RUNTIME_DIR", fixture->tmpdir, TRUE);
  g_setenv ("DISPLAY", display, TRUE);
  g_setenv ("WLR_BACKENDS", "x11", TRUE);
}

static void
phoc_test_remove_tree (GFile *file)
{
  g_autoptr (GError) err = NULL;
  g_autoptr (GFileEnumerator) enumerator = NULL;

  enumerator = g_file_enumerate_children (file, G_FILE_ATTRIBUTE_STANDARD_NAME,
                                          G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                          NULL, NULL);

  while (enumerator != NULL) {
    GFile *child;
    gboolean ret;

    ret = g_file_enumerator_iterate (enumerator, NULL, &child, NULL, &err);
    g_assert_no_error (err);
    g_assert_true (ret);

    if (child == NULL)
      break;

    phoc_test_remove_tree (child);
  }

  g_assert_true (g_file_delete (file, NULL, &err));
  g_assert_no_error (err);
}

/**
 * phoc_test_teardown:
 * @fixture: Test fixture
 * @unused: Data for test setup
 *
 * Tears down the test environment that was setup with
 * phoc_test_full_shell_setup(). This function is meant to be used
 * with g_test_add().
 */
void
phoc_test_teardown (PhocTestFixture *fixture, gconstpointer unused)
{
  const char *display;

  g_autoptr (GFile) file = g_file_new_for_path (fixture->tmpdir);

  /* Preserve X11 display for xvfb-run */
  display = g_getenv ("DISPLAY");

  g_test_dbus_down (fixture->bus);
  g_clear_object (&fixture->bus);

  g_setenv ("DISPLAY", display, TRUE);
  phoc_test_remove_tree (file);
  g_free (fixture->tmpdir);
}
