// Unit tests

#include "../src/bitrate-speedtest-servers.c"

#include <libsoup/soup.h>

static void
test_normalize_base (void)
{
  g_autofree char *a = normalize_base ("https://example.com/speedtest");
  g_autofree char *b = normalize_base ("https://example.com/speedtest/");
  g_autofree char *c = normalize_base ("//example.com/");

  g_assert_cmpstr (a, ==, "https://example.com/speedtest/");
  g_assert_cmpstr (b, ==, "https://example.com/speedtest/");
  g_assert_cmpstr (c, ==, "https://example.com/");

  g_assert_null (normalize_base (NULL));
  g_assert_null (normalize_base (""));
  g_assert_null (normalize_base ("http://example.com/"));
  g_assert_null (normalize_base ("ftp://example.com/"));
}

static GBytes *
bytes_from (const char *s)
{
  return g_bytes_new (s, strlen (s));
}

static void
test_parse_librespeed_list (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GBytes) json = bytes_from (
      "[{\"name\":\"Singapore\",\"server\":\"//sg.example.com/\","
      "  \"dlURL\":\"backend/garbage.php\",\"ulURL\":\"backend/empty.php\","
      "  \"pingURL\":\"backend/empty.php\"},"
      " {\"name\":\"Insecure\",\"server\":\"http://plain.example.com/\"}]");

  g_assert_null (parse_librespeed_list (self, json));
  g_assert_cmpuint (bitrate_speedtest_get_n_servers (self), ==, 1);
  g_assert_cmpstr (bitrate_speedtest_get_server_base_at (self, 0), ==, "https://sg.example.com/");
}

static void
test_find_by_base (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GBytes) json = bytes_from (
      "[{\"name\":\"Manila\",\"server\":\"//one.example.com/\"}]");

  g_assert_null (parse_librespeed_list (self, json));

  g_assert_nonnull (find_by_base (self, "https://one.example.com/"));
  g_assert_null (find_by_base (self, "https://other.example.com/"));
  g_assert_null (find_by_base (self, NULL));
}

static void
test_parse_librespeed_invalid (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GBytes) not_json = bytes_from ("not json");
  g_autoptr (GBytes) not_array = bytes_from ("{\"server\":\"//a.example.com/\"}");
  g_autoptr (GBytes) empty = bytes_from ("[]");
  g_autoptr (GBytes) only_insecure = bytes_from ("[{\"server\":\"http://a.example.com/\"}]");

  g_assert_nonnull (parse_librespeed_list (self, not_json));
  g_assert_nonnull (parse_librespeed_list (self, not_array));
  g_assert_nonnull (parse_librespeed_list (self, empty));
  g_assert_nonnull (parse_librespeed_list (self, only_insecure));
  g_assert_cmpuint (bitrate_speedtest_get_n_servers (self), ==, 0);
}

static void
test_parse_librespeed_skips_bad_entries (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GBytes) json = bytes_from (
      "[null,\n"
      " {\"name\":\"A\",\"server\":\"//a.example.com/\"},\n"
      // same server again, spelled differently
      " {\"name\":\"A again\",\"server\":\"https://a.example.com\"},\n"
      " {\"name\":\"Plain\",\"server\":\"http://b.example.com/\"},\n"
      " {\"name\":\"No server\"}]");

  g_assert_null (parse_librespeed_list (self, json));
  g_assert_cmpuint (bitrate_speedtest_get_n_servers (self), ==, 1);
  g_assert_cmpstr (bitrate_speedtest_get_server_name_at (self, 0), ==, "A · LibreSpeed");
}

static void
test_parse_librespeed_default_paths (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GBytes) json = bytes_from (
      "[{\"name\":\"Full\",\"server\":\"//full.example.com/\","
      "  \"dlURL\":\"dl.php\",\"ulURL\":\"ul.php\",\"pingURL\":\"ping.php\"},\n"
      " {\"name\":\"Bare\",\"server\":\"//bare.example.com/\"}]");
  Candidate *full, *bare;

  g_assert_null (parse_librespeed_list (self, json));

  full = find_by_base (self, "https://full.example.com/");
  g_assert_cmpstr (full->dl_path, ==, "dl.php");
  g_assert_cmpstr (full->ul_path, ==, "ul.php");
  g_assert_cmpstr (full->ping_path, ==, "ping.php");

  // paths missing from the list fall back to the LibreSpeed defaults
  bare = find_by_base (self, "https://bare.example.com/");
  g_assert_cmpstr (bare->dl_path, ==, "garbage.php");
  g_assert_cmpstr (bare->ul_path, ==, "empty.php");
  g_assert_cmpstr (bare->ping_path, ==, "empty.php");
}

static void
on_servers_changed (BitrateSpeedtest *t,
                    guint *count)
{
  (*count)++;
}

static void
test_parse_server_list_sorts_by_name (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (BitrateSpeedtest) fresh_self = bitrate_speedtest_new ();
  g_autoptr (GBytes) json = bytes_from (
      "[{\"name\":\"Zulu\",\"server\":\"//z.example.com/\"},\n"
      " {\"name\":\"Alpha\",\"server\":\"//a.example.com/\"},\n"
      " {\"name\":\"Mike\",\"server\":\"//m.example.com/\"}]");
  g_autoptr (GBytes) empty = bytes_from ("[]");
  guint changed = 0;
  guint fresh_changed = 0;

  // keep the background probe off the network
  bitrate_speedtest_set_preload_enabled (self, FALSE);
  g_signal_connect (self, "servers-changed", G_CALLBACK (on_servers_changed), &changed);

  g_assert_null (parse_server_list (self, BITRATE_BACKEND_LIBRESPEED, json));
  g_assert_cmpuint (changed, ==, 1);
  g_assert_cmpuint (bitrate_speedtest_get_n_servers (self), ==, 3);
  g_assert_cmpstr (bitrate_speedtest_get_server_name_at (self, 0), ==, "Alpha · LibreSpeed");
  g_assert_cmpstr (bitrate_speedtest_get_server_name_at (self, 1), ==, "Mike · LibreSpeed");
  g_assert_cmpstr (bitrate_speedtest_get_server_name_at (self, 2), ==, "Zulu · LibreSpeed");

  // an empty first load fails and must not notify anyone
  bitrate_speedtest_set_preload_enabled (fresh_self, FALSE);
  g_signal_connect (fresh_self, "servers-changed", G_CALLBACK (on_servers_changed), &fresh_changed);

  g_assert_nonnull (parse_server_list (fresh_self, BITRATE_BACKEND_LIBRESPEED, empty));
  g_assert_cmpuint (fresh_changed, ==, 0);
}

#define GOOD_NAME "Test server"
#define GOOD_BASE "https://example.com/speedtest/"
#define GOOD_DL "garbage.php"
#define GOOD_UL "empty.php"
#define GOOD_PING "empty.php"

// builds a saved best-server state that was measured `age` seconds ago
static GVariant *
make_state (const char *name,
            gint32 backend,
            const char *base,
            const char *dl,
            const char *ul,
            const char *ping,
            gint64 age)
{
  return g_variant_ref_sink (g_variant_new ("(sissssx)", name, backend, base, dl, ul, ping,
                                            g_get_real_time () / G_USEC_PER_SEC - age));
}

static void
test_cached_state_round_trip (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GVariant) state = make_state (GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, GOOD_BASE,
                                           "dl.php", "ul.php", "ping.php", 30);
  g_autoptr (GVariant) saved = NULL;
  gint64 expected = g_get_real_time () / G_USEC_PER_SEC - 30;
  const char *name, *base, *dl, *ul, *ping;
  gint32 backend;
  gint64 measured;

  bitrate_speedtest_set_best_server_state (self, state);
  g_assert_cmpstr (bitrate_speedtest_get_best_server (self), ==, GOOD_NAME);

  saved = bitrate_speedtest_get_best_server_state (self);
  g_assert_nonnull (saved);
  g_assert_false (g_variant_is_floating (saved));

  g_variant_get (saved, "(&si&s&s&s&sx)", &name, &backend, &base, &dl, &ul, &ping, &measured);
  g_assert_cmpstr (name, ==, GOOD_NAME);
  g_assert_cmpint (backend, ==, BITRATE_BACKEND_LIBRESPEED);
  g_assert_cmpstr (base, ==, GOOD_BASE);
  g_assert_cmpstr (dl, ==, "dl.php");
  g_assert_cmpstr (ul, ==, "ul.php");
  g_assert_cmpstr (ping, ==, "ping.php");

  // the timestamp survives, give or take the time the test itself took
  g_assert_cmpint (ABS (measured - expected), <=, 2);
}

typedef struct
{
  const char *why;
  const char *name;
  gint32 backend;
  const char *base;
  const char *dl;
  const char *ul;
  const char *ping;
  gint64 age;
} BadState;

static const BadState bad_states[] = {
  { "empty name", "", BITRATE_BACKEND_LIBRESPEED, GOOD_BASE, GOOD_DL, GOOD_UL, GOOD_PING, 5 },
  { "expired", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, GOOD_BASE, GOOD_DL, GOOD_UL, GOOD_PING, 120 },
  { "from the future", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, GOOD_BASE, GOOD_DL, GOOD_UL, GOOD_PING, -60 },
  { "negative backend", GOOD_NAME, -1, GOOD_BASE, GOOD_DL, GOOD_UL, GOOD_PING, 5 },
  { "unknown backend", GOOD_NAME, BITRATE_N_BACKENDS, GOOD_BASE, GOOD_DL, GOOD_UL, GOOD_PING, 5 },
  { "plain http base", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, "http://example.com/speedtest/", GOOD_DL, GOOD_UL, GOOD_PING, 5 },
  { "base without trailing slash", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, "https://example.com/speedtest", GOOD_DL, GOOD_UL, GOOD_PING, 5 },
  { "absolute download path", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, GOOD_BASE, "/etc/passwd", GOOD_UL, GOOD_PING, 5 },
  { "upload path is a full URL", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, GOOD_BASE, GOOD_DL, "https://evil.example/x", GOOD_PING, 5 },
  { "ping path with a space", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, GOOD_BASE, GOOD_DL, GOOD_UL, "a b.php", 5 },
  { "empty download path", GOOD_NAME, BITRATE_BACKEND_LIBRESPEED, GOOD_BASE, "", GOOD_UL, GOOD_PING, 5 },
};

static void
test_cached_state_rejects_bad_input (void)
{
  for (guint i = 0; i < G_N_ELEMENTS (bad_states); i++)
    {
      const BadState *b = &bad_states[i];
      g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
      g_autoptr (GVariant) state = make_state (b->name, b->backend, b->base,
                                               b->dl, b->ul, b->ping, b->age);

      g_test_message ("rejects: %s", b->why);
      bitrate_speedtest_set_best_server_state (self, state);

      g_assert_null (bitrate_speedtest_get_best_server (self));
      g_assert_null (bitrate_speedtest_get_best_server_state (self));
    }
}

static void
test_cached_state_ignores_garbage (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GVariant) wrong_type = g_variant_ref_sink (g_variant_new_string ("nope"));

  bitrate_speedtest_set_best_server_state (self, NULL);
  bitrate_speedtest_set_best_server_state (self, wrong_type);

  g_assert_null (bitrate_speedtest_get_best_server (self));
}

static void
test_cached_state_keeps_fresh_one (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autoptr (GVariant) first = make_state ("First", BITRATE_BACKEND_LIBRESPEED, GOOD_BASE,
                                           GOOD_DL, GOOD_UL, GOOD_PING, 5);
  g_autoptr (GVariant) second = make_state ("Second", BITRATE_BACKEND_LIBRESPEED, GOOD_BASE,
                                            GOOD_DL, GOOD_UL, GOOD_PING, 5);

  bitrate_speedtest_set_best_server_state (self, first);
  bitrate_speedtest_set_best_server_state (self, second);

  // a result that is still fresh is not replaced by a saved one
  g_assert_cmpstr (bitrate_speedtest_get_best_server (self), ==, "First");
}

static void
test_build_url (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();
  g_autofree char *plain = NULL;
  g_autofree char *with_query = NULL;
  g_autofree char *with_extra = NULL;

  self->base = g_strdup ("https://example.com/speedtest/");

  plain = bitrate_speedtest_build_url (self, "garbage.php", NULL);
  with_query = bitrate_speedtest_build_url (self, "empty.php?x=1", NULL);
  with_extra = bitrate_speedtest_build_url (self, "garbage.php", "ckSize=4");

  // the random r= value keeps responses from being cached
  g_assert_true (g_regex_match_simple (
      "^https://example\\.com/speedtest/garbage\\.php\\?r=[0-9]+$", plain, 0, 0));
  g_assert_true (g_regex_match_simple (
      "^https://example\\.com/speedtest/empty\\.php\\?x=1&r=[0-9]+$", with_query, 0, 0));
  g_assert_true (g_regex_match_simple (
      "^https://example\\.com/speedtest/garbage\\.php\\?r=[0-9]+&ckSize=4$", with_extra, 0, 0));
}

static void
test_test_duration_is_clamped (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();

  g_assert_cmpuint (self->test_seconds, ==, DEFAULT_TEST_SECONDS);

  bitrate_speedtest_set_test_duration (self, 1);
  g_assert_cmpuint (self->test_seconds, ==, MIN_TEST_SECONDS);

  bitrate_speedtest_set_test_duration (self, 20);
  g_assert_cmpuint (self->test_seconds, ==, 20);

  bitrate_speedtest_set_test_duration (self, 600);
  g_assert_cmpuint (self->test_seconds, ==, MAX_TEST_SECONDS);
}

static void
test_skip_phases (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();

  bitrate_speedtest_set_skip_phases (self, TRUE, FALSE);
  g_assert_true (self->skip_download);
  g_assert_false (self->skip_upload);

  bitrate_speedtest_set_skip_phases (self, FALSE, TRUE);
  g_assert_false (self->skip_download);
  g_assert_true (self->skip_upload);

  // a test with nothing to transfer is not allowed
  bitrate_speedtest_set_skip_phases (self, TRUE, TRUE);
  g_assert_false (self->skip_download && self->skip_upload);
}

static void
test_data_used (void)
{
  g_autoptr (BitrateSpeedtest) self = bitrate_speedtest_new ();

  self->dl_bytes = 100;
  self->ul_bytes = 50;
  self->bytes = 30;

  // the running phase reports its live counter on top of what finished before
  self->phase = BITRATE_PHASE_DOWNLOAD;
  g_assert_cmpint (bitrate_speedtest_get_data_used (self), ==, 30);

  self->phase = BITRATE_PHASE_UPLOAD;
  g_assert_cmpint (bitrate_speedtest_get_data_used (self), ==, 130);

  self->phase = BITRATE_PHASE_DONE;
  g_assert_cmpint (bitrate_speedtest_get_data_used (self), ==, 150);
}

typedef struct
{
  GMainLoop *loop;
  GArray *phases;
  gboolean saw_ping;
} Flow;

static void
on_phase (BitrateSpeedtest *t, int phase, Flow *f)
{
  g_array_append_val (f->phases, phase);

  if (phase == BITRATE_PHASE_FAILED)
    g_main_loop_quit (f->loop);
}

static void
on_ping_finished (BitrateSpeedtest *t, Flow *f)
{
  f->saw_ping = TRUE;
  g_main_loop_quit (f->loop);
}

static void
server_cb (SoupServer *server, SoupServerMessage *msg, const char *path, GHashTable *query, gpointer user_data)
{
  soup_server_message_set_status (msg, SOUP_STATUS_OK, NULL);
  soup_server_message_set_response (msg, "text/plain", SOUP_MEMORY_COPY, "0", 1);
}

static gboolean
timeout_cb (gpointer data)
{
  g_main_loop_quit (data);
  return G_SOURCE_REMOVE;
}

static void
test_ping_then_download (void)
{
  g_autoptr (SoupServer) server = soup_server_new (NULL, NULL);
  g_autoptr (GError) error = NULL;
  g_autoptr (BitrateSpeedtest) t = bitrate_speedtest_new ();
  g_autofree char *url = NULL;
  g_autoptr (GSList) uris = NULL;
  Flow f = { 0 };

  soup_server_add_handler (server, NULL, server_cb, NULL, NULL);
  soup_server_listen_local (server, 0, 0, &error);
  g_assert_no_error (error);

  uris = soup_server_get_uris (server);
  url = g_strdup_printf ("http://127.0.0.1:%u/speedtest/", g_uri_get_port (uris->data));
  g_slist_free_full (g_steal_pointer (&uris), (GDestroyNotify) g_uri_unref);

  g_setenv ("BITRATE_SERVER_URL", url, TRUE);

  f.loop = g_main_loop_new (NULL, FALSE);
  f.phases = g_array_new (FALSE, FALSE, sizeof (int));
  g_signal_connect (t, "phase-changed", G_CALLBACK (on_phase), &f);
  g_signal_connect (t, "ping-finished", G_CALLBACK (on_ping_finished), &f);

  g_timeout_add_seconds (15, timeout_cb, f.loop);
  bitrate_speedtest_start (t);
  g_main_loop_run (f.loop);

  bitrate_speedtest_cancel (t);

  g_assert_cmpuint (f.phases->len, >=, 2);
  g_assert_cmpint (g_array_index (f.phases, int, 0), ==, BITRATE_PHASE_PING);
  g_assert_cmpint (g_array_index (f.phases, int, 1), ==, BITRATE_PHASE_DOWNLOAD);
  g_assert_true (f.saw_ping);
  g_assert_cmpfloat (bitrate_speedtest_get_ping (t), >, 0.0);

  g_unsetenv ("BITRATE_SERVER_URL");
  g_array_free (f.phases, TRUE);
  g_main_loop_unref (f.loop);
}

static void
test_unreachable_server_fails (void)
{
  g_autoptr (BitrateSpeedtest) t = bitrate_speedtest_new ();
  Flow f = { 0 };

  g_setenv ("BITRATE_SERVER_URL", "http://127.0.0.1:1/speedtest/", TRUE);

  f.loop = g_main_loop_new (NULL, FALSE);
  f.phases = g_array_new (FALSE, FALSE, sizeof (int));
  g_signal_connect (t, "phase-changed", G_CALLBACK (on_phase), &f);

  g_timeout_add_seconds (15, timeout_cb, f.loop);
  bitrate_speedtest_start (t);
  g_main_loop_run (f.loop);

  g_assert_cmpint (bitrate_speedtest_get_phase (t), ==, BITRATE_PHASE_FAILED);

  g_unsetenv ("BITRATE_SERVER_URL");
  g_array_free (f.phases, TRUE);
  g_main_loop_unref (f.loop);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/servers/normalize-base", test_normalize_base);
  g_test_add_func ("/servers/parse-librespeed", test_parse_librespeed_list);
  g_test_add_func ("/servers/find-by-base", test_find_by_base);
  g_test_add_func ("/servers/parse-librespeed-invalid", test_parse_librespeed_invalid);
  g_test_add_func ("/servers/parse-librespeed-skips-bad-entries", test_parse_librespeed_skips_bad_entries);
  g_test_add_func ("/servers/parse-librespeed-default-paths", test_parse_librespeed_default_paths);
  g_test_add_func ("/servers/parse-list-sorts-by-name", test_parse_server_list_sorts_by_name);
  g_test_add_func ("/servers/cached-state/round-trip", test_cached_state_round_trip);
  g_test_add_func ("/servers/cached-state/rejects-bad-input", test_cached_state_rejects_bad_input);
  g_test_add_func ("/servers/cached-state/ignores-garbage", test_cached_state_ignores_garbage);
  g_test_add_func ("/servers/cached-state/keeps-fresh-one", test_cached_state_keeps_fresh_one);
  g_test_add_func ("/engine/build-url", test_build_url);
  g_test_add_func ("/engine/test-duration-is-clamped", test_test_duration_is_clamped);
  g_test_add_func ("/engine/skip-phases", test_skip_phases);
  g_test_add_func ("/engine/data-used", test_data_used);
  g_test_add_func ("/engine/ping-then-download", test_ping_then_download);
  g_test_add_func ("/engine/unreachable-server-fails", test_unreachable_server_fails);

  return g_test_run ();
}

