# awgm-xhttpd-acl

[Русский](README.md) · **English**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE) [![Platform](https://img.shields.io/badge/Entware-aarch64%20%7C%20glibc%202.27-334155.svg)](#compatibility) [![AWG-Manager](https://img.shields.io/badge/AWG--Manager-≥%202.21.0-0f766e.svg)](https://github.com/hoaxisr/awg-manager) [![Build aarch64](https://github.com/color-off/awgm-xhttpd-acl/actions/workflows/build.yml/badge.svg)](https://github.com/color-off/awgm-xhttpd-acl/actions/workflows/build.yml)

awgm-xhttpd-acl is a granular `LD_PRELOAD` filter (ACL by IP/CIDR, ports, and protocols) for the `awgm-xhttpd` VLESS server from the [hoaxisr/awg-manager](https://github.com/hoaxisr/awg-manager) project. It allows for surgical access control to local resources when using a VLESS server in **AWG-Manager** (version >= 2.21.0).

Special thanks to the AWG-Manager developers.

> **Constraints and Scope**
> * This is a personal configuration example for the **Netcraze NC-1012** router.
> * By default, it grants access to **CrazeDNS** local domain names (the router acts as a reverse proxy for the local network), restricting everything else.
> * The project is a temporary solution until native ACL rules appear in AWG-Manager, *ideally in the UI*.
> * This is an independent repository (not a fork) and is not affiliated with the authors of [hoaxisr/awg-manager](https://github.com/hoaxisr/awg-manager).
> * Provided "AS IS" — use at your own risk.

---

## Why is this needed

In native `awgm-xhttpd`, VLESS client access to the local network is controlled by the `allow_private` binary toggle:

| AWG-Manager Mode | Behavior |
| --- | --- |
| **"LAN closed"** (`allow_private=0`) | All private, local, and service IPv4/IPv6 ranges are blocked (including internal CrazeDNS addresses `198.51.100.0/24`). |
| **"LAN open"** (`allow_private=1`) | Access is granted to the entire local network, router loopback (`127.0.0.0/8`, `::1`), and all local host ports. |

`awgm-xhttpd-acl` allows you to keep the **"LAN open"** mode in the panel, while restoring a strict blocking policy (1-to-1 parity with `allow_private=0` in `sniff_and_dial.c`), granting access **only to explicitly listed hosts, ports, and protocols** (e.g., a specific CrazeDNS address or a local HTTPS server).

## How it works

![awgm-xhttpd-acl workflow](docs/images/work_EN.jpg)

1. The original `/opt/bin/awgm-xhttpd` is renamed to `/opt/bin/awgm-xhttpd.bin`, and a shell wrapper is placed in its stead:
   ```sh
   exec env LD_PRELOAD=/opt/lib/xhttpd_acl.so /opt/bin/awgm-xhttpd.bin "$@"
   ```
2. `exec` preserves the PID and process context — the AWG-Manager web panel and hot `reload` of users continue to function normally.
3. The `xhttpd_acl.so` library intercepts outgoing `connect()`, `sendto()`, and `sendmsg()` calls, checking the destination against `/opt/etc/xhttpd_acl.conf`.
4. **Start-up loading (lock-free):** `/opt/etc/xhttpd_acl.conf` is read once upon `awgm-xhttpd` startup without mutexes or disk checks during traffic; after editing rules, simply restart VLESS in the AWG-Manager panel (recompilation is not required).
5. **Security and routing:** if the `PROTECT` list in the config is missing, unreadable, or empty, a *fail-closed* mode is triggered with a one-time diagnostic log entry in `/tmp/xhttpd_acl.log`; the FakeIP pool `198.18.0.0/15` (`fircd` / AWGM Route) and local DNS sockets `127.0.0.1:53`, `127.0.0.1:3553` continue to work as expected.

## Rule syntax (`/opt/etc/xhttpd_acl.conf`)

Rules are checked from top to bottom (first match wins):

```ini
# Format: [ALLOW|DENY] <IP[/CIDR]>[:<PORT|PORT1-PORT2|*>][/<TCP|UDP|ANY>]
127.0.0.1:53/ANY                  # System DNS (ndnproxy)
127.0.0.1:3553/ANY                # AWGM Route DNS (fircd)

198.51.100.10:443/TCP             # Example: Access to local CrazeDNS domain via HTTPS
192.168.1.100:443/TCP             # Example: Access only to 443/TCP of a local host
DENY  192.168.1.100:22/TCP        # Explicit deny (place above broader ALLOW rules)
```

A full template including the `PROTECT` subnet list, `BLOCK_IPV6_LOCAL`, and the `LOG` parameter can be found in [`config/xhttpd_acl.conf.example`](config/xhttpd_acl.conf.example).

## Compatibility

* **Tested on:** Netcraze NC-1012 (KeeneticOS / Netcraze), Entware `aarch64-k3.10` (`glibc 2.27`), **AWG-Manager ≥ 2.21.0**, `awgm-xhttpd 1.0.0-c`.
* **Constraint (`LD_PRELOAD`):** works only with the dynamically linked `awgm-xhttpd` binary (verified via `/proc/<PID>/maps` at Stage 0).
* **Constraint (`mode=socks`):** full filtering is provided in `mode=router`, `direct`, and `interface`. In `mode=socks` with `allow_private=1`, the `awgm-xhttpd` daemon sends `127.0.0.0/8`, `198.51.100.0/24` (CrazeDNS), `169.254.0.0/16`, `0.0.0.0/8`, and local IPv6 traffic into the SOCKS5 tunnel (`127.0.0.1:1099`), bypassing `LD_PRELOAD`.

## Repository structure

```text
awgm-xhttpd-acl/
├── .github/workflows/build.yml   # Auto-build xhttpd_acl-aarch64.so (Ubuntu 18.04 / glibc 2.27)
├── config/
│   └── xhttpd_acl.conf.example   # ACL rules template (ASCII for BusyBox/Entware)
├── docs/
│   ├── INSTALL.md                # Clean install, build (Releases / Docker / router) and verification
│   └── UPDATE.md                 # Procedure for updating AWG-Manager without losing filtering
├── scripts/
│   ├── rewrap.sh                 # Safe installation and wrapper restoration
│   └── uninstall.sh              # Full rollback to original binary
├── src/
│   └── xhttpd_acl.c              # Source code for the LD_PRELOAD library
├── .gitignore
├── LICENSE                       # MIT License
├── README.md
└── README_EN.md
```

## File placement on the router

### Working files (Entware `/opt`)

```text
/opt/
├── bin/
│   ├── awgm-xhttpd               # Shell-wrapper (755): runs .bin with LD_PRELOAD
│   └── awgm-xhttpd.bin           # Original AWG-Manager binary (renamed by rewrap.sh)
├── etc/
│   └── xhttpd_acl.conf           # Active ACL rules (644, loaded at process startup)
├── lib/
│   └── xhttpd_acl.so             # LD_PRELOAD interception library (755)
└── root/
    ├── xhttpd_acl_rewrap.sh      # Wrapper installation/restoration script (755)
    └── xhttpd_acl_uninstall.sh   # Full uninstall/rollback script (755)

/tmp/
└── xhttpd_acl.log                # Diagnostic log in RAM (if LOG 1/2 or one-time fail-closed, max 256 KB)
```

### Backups

```text
/opt/root/xhttpd_backup/
└── awgm-xhttpd                   # Backup of the original AWG-Manager binary
```

* Created at Stage 0 and automatically updated every time `xhttpd_acl_rewrap.sh` runs after an `awg-manager` package update.
* Upon uninstallation (`xhttpd_acl_uninstall.sh`), the original is restored from this directory, and the backup itself remains on disk as a safety measure (can be removed manually if needed: `rm -rf /opt/root/xhttpd_backup`).

### Temporary files (only when building on the router — Method C)

If **Method C** is chosen from [`docs/INSTALL.md`](docs/INSTALL.md) (compiling directly on the router without GitHub Releases or Docker), temporary files are created and **completely removed after compilation** (~150–200 MB):

* **Entware packages (`opkg`):** `gcc` and all dependencies — the list before/after is recorded in `/tmp/opkg_before_gcc.txt` and `/tmp/opkg_after_gcc.txt`, after compilation all added packages are removed via `comm -13 ... | opkg remove --force-depends`.
* **Headers and temporary files:** `/opt/include/` (extracted `include.tar.gz` for `aarch64-k3.10`), `/tmp/include.tar.gz`, `/tmp/xhttpd_acl.c`, and the `/tmp/opkg_*_gcc.txt` lists.
* For **quick deployment** (`scripts/install.sh`), **Method A** (GitHub Releases), or **Method B** (Docker), the compiler and headers are **not installed** on the router (0 MB).

## Installation and maintenance

* **[Full instructions for installation, building, and verification →](docs/INSTALL.md)**
* **[Updating AWG-Manager without losing filtering →](docs/UPDATE.md)**

Short sequence after preparing `/opt/etc/xhttpd_acl.conf` and `/opt/lib/xhttpd_acl.so`:

```sh
chmod 755 /opt/root/xhttpd_acl_rewrap.sh /opt/root/xhttpd_acl_uninstall.sh
/opt/root/xhttpd_acl_rewrap.sh
```

### Quick deployment (one-liner)

After a release with `xhttpd_acl-aarch64.so` is published (tag `v1.0.0`), run the following on your router via SSH:

```sh
curl -fsSL https://raw.githubusercontent.com/color-off/awgm-xhttpd-acl/main/scripts/install.sh | sh
```

### Quick rollback

```sh
/opt/root/xhttpd_acl_uninstall.sh
```

After rollback, restart VLESS in the AWG-Manager web interface and, if necessary, revert to **"LAN closed"** mode.

---

## Development note

Due to time constraints for reverse engineering, coding, and documentation, AI is used to accelerate development and simplify project maintenance.

## License

This project is distributed under the [MIT](LICENSE) license.