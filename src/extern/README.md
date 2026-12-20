# extern rootfs scripts

Lightroot support to make rootfs in an extern way for different distributions Linux.

## How to place if wanna support your new one

to unify the build steps, we have to place with following layout

- a build.py is required, with a default invoke by python, but how build.py orgs is free. A single file or a project can be fine.
- to differ the rootfs configures, one way is recommended: place the main rootfs_conf.toml to show what do you want to let your build differs!
- Recommand to use standard libraries and dependencies we given

