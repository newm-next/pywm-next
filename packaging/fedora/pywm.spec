Name:           pywm
# Taken from setup.py by srpm.sh
Version:        @VERSION@
Release:        1%{?dist}
Summary:        Wayland compositor library for Python, based on wlroots

# wlroots is MIT as well
License:        MIT
URL:            https://github.com/newm-next/pywm-next
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  gcc
BuildRequires:  meson
BuildRequires:  ninja-build
BuildRequires:  glslang
BuildRequires:  hwdata-devel
BuildRequires:  python3-devel
BuildRequires:  pyproject-rpm-macros
BuildRequires:  python3-setuptools
BuildRequires:  python3-pip
BuildRequires:  python3-wheel
BuildRequires:  pkgconfig(egl)
BuildRequires:  pkgconfig(gbm)
BuildRequires:  pkgconfig(glesv2)
BuildRequires:  pkgconfig(lcms2)
BuildRequires:  pkgconfig(libdisplay-info)
BuildRequires:  pkgconfig(libdrm)
BuildRequires:  pkgconfig(libinput)
BuildRequires:  pkgconfig(libliftoff)
BuildRequires:  pkgconfig(libseat)
BuildRequires:  pkgconfig(libudev)
BuildRequires:  pkgconfig(pixman-1)
BuildRequires:  pkgconfig(vulkan)
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(wayland-cursor)
BuildRequires:  pkgconfig(wayland-egl)
BuildRequires:  pkgconfig(wayland-protocols)
BuildRequires:  pkgconfig(wayland-server)
BuildRequires:  pkgconfig(xcb-errors)
BuildRequires:  pkgconfig(xcb-icccm)
BuildRequires:  pkgconfig(xcb-renderutil)
BuildRequires:  pkgconfig(xkbcommon)
BuildRequires:  pkgconfig(xwayland)
# For the check
BuildRequires:  python3-cairo
BuildRequires:  python3-evdev
BuildRequires:  python3-imageio
BuildRequires:  python3-numpy

%global _description %{expand:
PyWM is a compositor library: a small compositor in C, based on wlroots, which
leaves everything apart from rendering and input to Python. It is the base of
newm-next.}

%description %_description

%package -n python3-%{name}
Summary:        %{summary}
Provides:       bundled(wlroots) = 0.20.3
Recommends:     xorg-x11-server-Xwayland

%description -n python3-%{name} %_description

%prep
%autosetup

%build
%pyproject_wheel

%install
%pyproject_install
%pyproject_save_files -l pywm

%check
%{py3_test_envvars} %{python3} -c "import pywm, pywm._pywm"

%files -n python3-%{name} -f %{pyproject_files}
%doc README.md

%changelog
