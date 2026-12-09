Name:           bitrate
Version:        0.6.1
Release:        1%{?dist}
Summary:        A utility to test internet connection speed
License:        GPL-3.0-or-later
URL:            https://github.com/vani-tty1/bitrate
Source0:        %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  meson >= 1.7.0
BuildRequires:  gcc gettext blueprint-compiler
BuildRequires:  desktop-file-utils libappstream-glib appstream
BuildRequires:  pkgconfig(gtk4)
BuildRequires:  pkgconfig(libadwaita-1) >= 1.8
BuildRequires:  pkgconfig(libsoup-3.0)
BuildRequires:  pkgconfig(json-glib-1.0)
BuildRequires:  pkgconfig(glib-2.0)
Requires:       hicolor-icon-theme gtk4 libadwaita json-glib libsoup3

%description
A speedtest app using librespeed servers.

%prep
%autosetup -n %{name}-%{version}

%build
%meson
%meson_build

%install
%meson_install
%find_lang %{name}

%check
%meson_test

%files -f %{name}.lang
%license COPYING
%doc README.md
%{_bindir}/bitrate
%{_metainfodir}/io.github.vani_tty1.bitrate.metainfo.xml
%{_datadir}/applications/io.github.vani_tty1.bitrate.desktop
%{_datadir}/glib-2.0/schemas/io.github.vani_tty1.bitrate.gschema.xml
%{_datadir}/icons/hicolor/scalable/apps/io.github.vani_tty1.bitrate.svg
%{_datadir}/icons/hicolor/symbolic/apps/io.github.vani_tty1.bitrate-symbolic.svg
%{_datadir}/dbus-1/services/io.github.vani_tty1.bitrate.service

%changelog
%autochangelog