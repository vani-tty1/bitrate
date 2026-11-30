test_deps = [
  dependency('libsoup-3.0'),
  dependency('json-glib-1.0'),
  cc.find_library('m', required: false),
]

test_engine = executable('test-engine',
  [
    'engine-tests.c',
    '../src/bitrate-speedtest.c',
    '../src/bitrate-speedtest-ping.c',
    '../src/bitrate-speedtest-transfer.c',
  ],
  include_directories: include_directories('../src'),
  dependencies: test_deps,
)

test('Test engine', test_engine,
  protocol: 'tap',
  timeout: 60,
)
