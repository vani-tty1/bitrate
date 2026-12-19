// Unit tests for the speed and latency formatting helpers

#include "../src/bitrate-format.h"

static void
assert_mbps (double mbps,
             const char *expected)
{
  g_autofree char *s = bitrate_format_mbps (mbps);

  g_assert_cmpstr (s, ==, expected);
}

static void
assert_ms (double ms,
           gboolean with_unit,
           const char *expected)
{
  g_autofree char *s = bitrate_format_ms (ms, with_unit);

  g_assert_cmpstr (s, ==, expected);
}

static void
test_format_mbps (void)
{
  // one decimal below 100, none up to 1000, then Gbit/s with two decimals
  assert_mbps (0.0, "0.0 Mbit/s");
  assert_mbps (5.5, "5.5 Mbit/s");
  assert_mbps (99.9, "99.9 Mbit/s");
  assert_mbps (100.0, "100 Mbit/s");
  assert_mbps (250.4, "250 Mbit/s");
  assert_mbps (999.0, "999 Mbit/s");
  assert_mbps (1000.0, "1.00 Gbit/s");
  assert_mbps (2500.0, "2.50 Gbit/s");
}

static void
test_format_ms (void)
{
  // one decimal below 10 ms, whole milliseconds from there on
  assert_ms (0.5, TRUE, "0.5 ms");
  assert_ms (9.9, TRUE, "9.9 ms");
  assert_ms (10.0, TRUE, "10 ms");
  assert_ms (42.4, TRUE, "42 ms");
}

static void
test_format_ms_without_unit (void)
{
  assert_ms (0.5, FALSE, "0.5");
  assert_ms (10.0, FALSE, "10");
  assert_ms (42.4, FALSE, "42");
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/format/mbps", test_format_mbps);
  g_test_add_func ("/format/ms", test_format_ms);
  g_test_add_func ("/format/ms-without-unit", test_format_ms_without_unit);

  return g_test_run ();
}
