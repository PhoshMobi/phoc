/*
 * Copyright (C) 2023-2025 Phosh.mobi e.V.
 *
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 */

#include "testlib.h"

typedef struct {
  PhocTestXdgToplevelSurface *xs;
  enum zxdg_toplevel_decoration_v1_mode mode;
} DecoTestData;


static void
decoration_handle_configure (void                               *data,
                             struct zxdg_toplevel_decoration_v1 *decoration,
                             uint32_t                            mode)
{
  DecoTestData *test = data;

  test->mode = mode;
  /* The mode applies with the xdg_surface.configure that follows */
  test->xs->configured = FALSE;
}


static const struct zxdg_toplevel_decoration_v1_listener decoration_listener = {
  .configure = decoration_handle_configure,
};


static void
set_mode (PhocTestClientGlobals                *globals,
          struct zxdg_toplevel_decoration_v1   *decoration,
          DecoTestData                         *test,
          enum zxdg_toplevel_decoration_v1_mode mode)
{
  zxdg_toplevel_decoration_v1_set_mode (decoration, mode);

  /* The compositor uses the new mode once we acked the configure event and committed */
  while (test->mode != mode || !test->xs->configured)
    g_assert_cmpint (wl_display_dispatch (globals->display), !=, -1);
}


static gboolean
test_client_xdg_decoration_server_side (PhocTestClientGlobals *globals, gpointer data)
{
  PhocTestXdgToplevelSurface *xs;
  guint32 color = PHOC_TEST_OPAQUE | PHOC_TEST_GREEN;
  struct zxdg_toplevel_decoration_v1 *toplevel_decoration;
  DecoTestData test = { 0 };

  xs = phoc_test_xdg_toplevel_new (globals, 0, 0, "server-side-decoration");
  g_assert_nonnull (xs);

  toplevel_decoration = zxdg_decoration_manager_v1_get_toplevel_decoration (
    globals->decoration_manager, xs->xdg_toplevel);
  test.xs = xs;
  zxdg_toplevel_decoration_v1_add_listener (toplevel_decoration, &decoration_listener, &test);

  /* As per protocol we need to set decoration before attaching a buffer */
  set_mode (globals, toplevel_decoration, &test, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);

  phoc_test_xdg_update_buffer (globals, xs, color);
  wl_display_flush (globals->display);

  phoc_assert_screenshot (globals, "test-xdg-decoration-server-side-1.png");

  set_mode (globals, toplevel_decoration, &test, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
  phoc_test_xdg_update_buffer (globals, xs, color);

  phoc_assert_screenshot (globals, "test-xdg-decoration-client-side-1.png");

  zxdg_toplevel_decoration_v1_destroy (toplevel_decoration);
  phoc_test_xdg_toplevel_free (xs);

  phoc_assert_screenshot (globals, "empty.png");

  return TRUE;
}


static gboolean
test_client_xdg_decoration_server_prepare (PhocServer *server, gpointer data)
{
  PhocDesktop *desktop = phoc_server_get_desktop (server);
  gboolean maximize = GPOINTER_TO_INT (data);
  g_autoptr (GSettings) settings = g_settings_new ("mobi.phosh.phoc");

  g_assert_nonnull (desktop);
  phoc_desktop_set_auto_maximize (desktop, maximize);
  g_settings_set_boolean (settings, "focus-frame", FALSE);

  return TRUE;
}


static void
test_xdg_decoration_server_side (void)
{
  PhocTestClientIface iface = {
    .server_prepare = test_client_xdg_decoration_server_prepare,
    .client_run     = test_client_xdg_decoration_server_side,
    .debug_flags    = PHOC_SERVER_DEBUG_FLAG_DISABLE_ANIMATIONS,
  };

  phoc_test_client_run (TEST_PHOC_CLIENT_TIMEOUT, &iface, GINT_TO_POINTER (FALSE));
}


int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  PHOC_TEST_ADD ("/phoc/xdg-decoration/server-side", test_xdg_decoration_server_side);

  return g_test_run ();
}
