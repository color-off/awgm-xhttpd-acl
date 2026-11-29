# awgm-xhttpd-acl

[Русский](README.md) · **English**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE) [![Platform](https://img.shields.io/badge/Entware-aarch64%20%7C%20glibc%202.27-334155.svg)](#compatibility) [![AWG-Manager](https://img.shields.io/badge/AWG--Manager-≥%202.21.0-0f766e.svg)](https://github.com/hoaxisr/awg-manager) [![Build aarch64](https://github.com/color-off/awgm-xhttpd-acl/actions/workflows/build.yml/badge.svg)](https://github.com/color-off/awgm-xhttpd-acl/actions/workflows/build.yml)

awgm-xhttpd-acl is a granular `LD_PRELOAD` filter (IP/CIDR, port, and protocol ACL) for the `awgm-xhttpd` VLESS server from [hoaxisr/awg-manager](https://github.com/hoaxisr/awg-manager), allowing fine-grained access restrictions to local resources when running the VLESS server in **AWG-Manager** (version >= 2.21.0).

Special thanks to the AWG-Manager developers.

> **Scope and Limitations**
> * This is a personal configuration example for the **Netcraze NC-1012** router.
> * By default, it grants access to local **CrazeDNS** domain names (with the router acting as a reverse proxy for the LAN) while restricting everything else.
> * This project is a temporary workaround until native ACL rules are implemented in AWG-Manager itself, *preferably in the UI*.
> * Standalone repository (not a fork), unaffiliated with the authors of [hoaxisr/awg-manager](https://github.com/hoaxisr/awg-manager).
> * Provided "AS IS" — use at your own risk.

---

## Why This Is Needed

In native `awgm-xhttpd`, VLESS client access to the LAN is controlled by the binary `allow_private` toggle:

| Mode in AWG-Manager | Behavior |
| --- | --- |
| **"LAN closed"** (`allow_private=0`) | Blocks all private, local, and reserved IPv4/IPv6 ranges (including internal CrazeDNS addresses `198.51.100.0/24`). |
| **"LAN open"** (`allow_private=1`) | Opens access to the entire LAN, the router loopback (`127.0.0.0/8`, `::1`), and all ports on local hosts. |

`awgm-xhttpd-acl` lets you keep the **"LAN open"** mode enabled in the panel while restoring the strict blocking policy (1-to-1 parity with `allow_private=0` in `sniff_and_dial.c`), allowing access **only to explicitly listed hosts, ports, and protocols** (for example, a specific CrazeDNS address or a local HTTPS server).

## How It Works

![How awgm-xhttpd-acl works](docs/images/work_EN.jpg)

1. The original `/opt/bin/awgm-xhttpd` is renamed to `/opt/bin/awgm-xhttpd.bin` and replaced with a shell wrapper:
   ```sh
   exec env LD_PRELOAD=/opt/lib/xhttpd_acl.so /opt/bin/awgm-xhttpd.bin "$@"
   ```
2. `exec` preserves the PID and process context — the AWG-Manager web panel and hot user `reload` continue to operate normally.
3. The `xhttpd_acl.so` library intercepts outbound `connect()`, `sendto()`, and `sendmsg()` calls, matching destinations against `/opt/etc/xhttpd_acl.conf`.
4. **Load on startup (lock-free):** `/opt/etc/xhttpd_acl.conf` is read once when `awgm-xhttpd` starts, with no mutexes or disk lookups on the traffic path; after editing rules, simply restart VLESS in the AWG-Manager panel (no recompilation needed).
5. **Safety and routing:** if the config is missing, unreadable, or has an empty `PROTECT` list, *fail-closed* mode activates with a one-time diagnostic log entry in `/tmp/xhttpd_acl.log`; the `198.18.0.0/15` FakeIP pool (`fircd` / AWGM Route) and local DNS sockets `127.0.0.1:53`, `127.0.0.1:3553` continue working normally.

## Rule Syntax (`/opt/etc/xhttpd_acl.conf`)

Rules are evaluated top-to-bottom (first match wins):

```ini
# Format: [ALLOW|DENY] <IP[/CIDR]>[:<PORT|PORT1-PORT2|*>][/<TCP|UDP|ANY>]
127.0.0.1:53/ANY                  # System DNS (ndnproxy)
127.0.0.1:3553/ANY                # AWGM Route DNS (fircd)

198.51.100.10:443/TCP             # Example: access to a local CrazeDNS domain over HTTPS
192.168.1.100:443/TCP             # Example: access only to 443/TCP on a local host
DENY  192.168.1.100:22/TCP        # Explicit deny (place above broader ALLOW rules)
```

A full template with the protected subnets list `PROTECT`, `BLOCK_IPV6_LOCAL`, and the `LOG` parameter is available in [`config/xhttpd_acl.conf.example`](config/xhttpd_acl.conf.example).

## Compatibility

* **Tested on:** Netcraze NC-1012 (KeeneticOS / Netcraze), Entware `aarch64-k3.10` (`glibc 2.27`), **AWG-Manager ≥ 2.21.0**, `awgm-xhttpd v1.0.0-c`.
* **Limitation:** `LD_PRELOAD` only works with a dynamically linked `awgm-xhttpd` binary (checked via `/proc/<PID>/maps` in Step 0).

## Repository Structure

```text
awgm-xhttpd-acl/
├── .github/workflows/build.yml   # Automated build of xhttpd_acl-aarch64.so (Ubuntu 18.04 / glibc 2.27)
├── config/
│   └── xhttpd_acl.conf.example   # ACL rules template (ASCII for BusyBox/Entware)
├── docs/
│   ├── INSTALL.md                # Fresh installation, build (Releases / Docker / router), and verification (RU)
│   └── UPDATE.md                 # Upgrading AWG-Manager without losing filtering (RU)
├── scripts/
│   ├── rewrap.sh                 # Safe wrapper installation and recovery
│   └── uninstall.sh              # Full rollback to the original binary
├── src/
│   └── xhttpd_acl.c              # LD_PRELOAD library source code
├── .gitignore
├── LICENSE                       # MIT License
├── README.md
└── README_EN.md
```

## File Layout on the Router

### Runtime Files (Entware `/opt`)

```text
/opt/
├── bin/
│   ├── awgm-xhttpd               # Shell wrapper (755): launches .bin with LD_PRELOAD
│   └── awgm-xhttpd.bin           # Original AWG-Manager binary (renamed by rewrap.sh)
├── etc/
│   └── xhttpd_acl.conf           # Active ACL rules (644, loaded on process startup)
├── lib/
│   └── xhttpd_acl.so             # LD_PRELOAD interception library (755)
└── root/
    ├── xhttpd_acl_rewrap.sh      # Wrapper install/restore script (755)
    └── xhttpd_acl_uninstall.sh   # Full rollback script (755)

/tmp/
└── xhttpd_acl.log                # Diagnostic log in RAM (when LOG 1/2 or one-time fail-closed, up to 256 KB)
```

### Backups

```text
/opt/root/xhttpd_backup/
└── awgm-xhttpd                   # Backup of the original AWG-Manager binary
```

* Created in Step 0 and automatically updated on every run of `xhttpd_acl_rewrap.sh` after upgrading the `awg-manager` package.
* During rollback (`xhttpd_acl_uninstall.sh`), the original binary is restored from this directory while the backup copy remains on disk as a safety net (remove manually if needed: `rm -rf /opt/root/xhttpd_backup`).

### Temporary Software and Files (Only When Building on the Router — Method C)

If **Method C** from [`docs/INSTALL.md`](docs/INSTALL.md) (RU) (compiling directly on the router without GitHub Releases or Docker) is used, the following are installed during the build and **completely removed after compilation** (~150–200 MB):

* **Entware packages (`opkg`):** `gcc` and all its dependencies — the before/after package lists are saved to `/tmp/opkg_before_gcc.txt` and `/tmp/opkg_after_gcc.txt`, and after the build all added packages are removed via `comm -13 ... | opkg remove --force-depends`.
* **Headers and temporary files:** `/opt/include/` (extracted `include.tar.gz` from the `aarch64-k3.10` branch), `/tmp/include.tar.gz`, `/tmp/xhttpd_acl.c`, and the `/tmp/opkg_*_gcc.txt` lists.
* With **quick deployment** (`scripts/install.sh`), **Method A** (GitHub Releases), or **Method B** (Docker), no compiler or headers are installed on the router (0 MB).

## Router File Layout

### Persistent Runtime Files (Entware `/opt`)

```text
/opt/
├── bin/
│   ├── awgm-xhttpd               # Shell wrapper (755): execs .bin with LD_PRELOAD
│   └── awgm-xhttpd.bin           # Original AWG-Manager binary (renamed by rewrap.sh)
├── etc/
│   └── xhttpd_acl.conf           # Active ACL rules (644, loaded once at startup)
├── lib/
│   └── xhttpd_acl.so             # Compiled LD_PRELOAD interceptor library (755)
└── root/
    ├── xhttpd_acl_rewrap.sh      # Wrapper installer / restorer script (755)
    └── xhttpd_acl_uninstall.sh   # Full rollback script (755)

/tmp/
└── xhttpd_acl.log                # Diagnostic log in RAM (when LOG 1/2 or one-time fail-closed event, capped at 256 KB)
```

### Backups

```text
/opt/root/xhttpd_backup/
└── awgm-xhttpd                   # Backup copy of the original AWG-Manager binary
```

* Created during Stage 0 and refreshed automatically whenever `xhttpd_acl_rewrap.sh` runs after an `awg-manager` package upgrade.
* During rollback (`xhttpd_acl_uninstall.sh`), the original binary is restored from this backup while the backup directory itself is kept as a safety net (remove manually if desired: `rm -rf /opt/root/xhttpd_backup`).

### Temporary Build Software & Files (On-Router Compilation — Method C Only)

If you choose **Method C** in [`docs/INSTALL.md`](docs/INSTALL.md) (compiling directly on the router without GitHub Releases or Docker), the following ~150–200 MB of temporary software and files are installed for the build and **completely removed immediately afterwards**:

* **Entware packages (`opkg`):** `gcc` and all of its transitive dependencies — package snapshots are recorded before/after installation in `/tmp/opkg_before_gcc.txt` and `/tmp/opkg_after_gcc.txt`, and every newly added package is removed via `comm -13 ... | opkg remove --force-depends`.
* **Headers & temporary files:** `/opt/include/` (extracted `include.tar.gz` for `aarch64-k3.10`), `/tmp/include.tar.gz`, `/tmp/xhttpd_acl.c`, and `/tmp/opkg_*_gcc.txt`.
* When using **Quick Install** (`scripts/install.sh`), **Method A** (GitHub Releases), or **Method B** (Docker cross-compilation), **no extra packages or headers are installed on the router** (0 MB footprint).

## Installation and Maintenance

* **[Full installation, build, and verification guide (RU) →](docs/INSTALL.md)**
* **[Upgrading AWG-Manager without losing filtering (RU) →](docs/UPDATE.md)**

Quick sequence after preparing `/opt/etc/xhttpd_acl.conf` and `/opt/lib/xhttpd_acl.so`:

```sh
chmod 755 /opt/root/xhttpd_acl_rewrap.sh /opt/root/xhttpd_acl_uninstall.sh
/opt/root/xhttpd_acl_rewrap.sh
```

### Quick Deploy (One Command)

Once a release containing `xhttpd_acl-aarch64.so` (tag `v1.0.0`) is published, run on the router over SSH:

```sh
curl -fsSL https://raw.githubusercontent.com/color-off/awgm-xhttpd-acl/main/scripts/install.sh | sh
```

### Quick Install (One Command)

Once a GitHub Release with `xhttpd_acl-aarch64.so` (e.g. tag `v1.0.0`) is published, run on the router via SSH:

```sh
curl -fsSL https://raw.githubusercontent.com/color-off/awgm-xhttpd-acl/main/scripts/install.sh | sh
```

### Quick Rollback

```sh
/opt/root/xhttpd_acl_uninstall.sh
```

After rolling back, restart VLESS in the AWG-Manager web interface and, if needed, switch back to **"LAN closed"** mode.

---

## Development Note

Due to limited time, AI is used to assist with reverse engineering, coding, and documentation to speed up development and simplify maintenance.

## License

This project is licensed under the [MIT](LICENSE) License.