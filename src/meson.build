blueprints = custom_target('blueprints',
  input: files(
    'bitrate-window.blp',
    'shortcuts-dialog.blp',
    'preferences-dialog.blp',
    'help-dialog.blp',
    'server-picker-dialog.blp',
    'refresh-error-dialog.blp',
  ),
  output: '.',
  command: [find_program('blueprint-compiler'), 'batch-compile', '@OUTPUT@', '@CURRENT_SOURCE_DIR@', '@INPUT@'],
)

bitrate_sources = [
  'main.c',
  'bitrate-application.c',
  'bitrate-details-dialog.c',
  'bitrate-format.c',
  'bitrate-gauge.c',
  'bitrate-history.c',
  'bitrate-preferences-dialog.c',
  'bitrate-server-picker.c',
  'bitrate-trends.c',
  'bitrate-window.c',
  'bitrate-speedtest.c',
  'bitrate-speedtest-ping.c',
  'bitrate-speedtest-servers.c',
  'bitrate-speedtest-transfer.c',
]

bitrate_deps = [
  dependency('gtk4'),
  dependency('libadwaita-1', version: '>= 1.8'),
  dependency('libsoup-3.0'),
  dependency('json-glib-1.0'),
  cc.find_library('m', required: false),
]

bitrate_sources += gnome.compile_resources('bitrate-resources',
  'bitrate.gresource.xml',
  source_dir: [meson.current_build_dir(), meson.project_build_root() / 'data'],
  dependencies: [appstream_file, blueprints],
  c_name: 'bitrate'
)

executable('bitrate', bitrate_sources,
  dependencies: bitrate_deps,
       install: true,
)
