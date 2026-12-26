# Package for Fedora

Built by [COPR](https://copr.fedorainfracloud.org/coprs/l0wigh/newm/), whenever a tag like `v0.3.2` is pushed.

- `pywm.spec`: what the package needs, and which files it has. New dependencies have to be added here
- `srpm.sh`: puts the current commit into a source package. The version is the one in `setup.py`
- `../../.copr/Makefile`: how COPR runs it

wlroots is built in, updates of the one in Fedora do not matter.

## Settings in COPR

Packages, New package, SCM: clone URL `https://github.com/newm-next/pywm-next`, committish empty, spec file `packaging/fedora/pywm.spec`,
build SRPM with `make srpm`, and "Webhook rebuild" enabled. The name of the package is `pywm`.

For the webhook, take the GitHub URL at Settings, Integrations of the project in COPR and add `pywm/` at its end. In the settings of the GitHub repository
choose content type `application/json`, and only the event "Branch or tag creation".

## New versions of Fedora

COPR adds them itself. If a build has failed or is missing, use "Rebuild" there.

## Trying it

In a container, with the repository in `/src`:

```sh
dnf -y install make rpm-build 'dnf-command(builddep)'
make -C /src -f .copr/Makefile srpm outdir=/tmp
dnf -y builddep /tmp/*.src.rpm
rpmbuild --rebuild /tmp/*.src.rpm
```
