# awgm-xhttpd-acl

**Русский** · [English](README_EN.md)

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE) [![Platform](https://img.shields.io/badge/Entware-aarch64%20%7C%20glibc%202.27-334155.svg)](#совместимость) [![AWG-Manager](https://img.shields.io/badge/AWG--Manager-≥%202.21.0-0f766e.svg)](https://github.com/hoaxisr/awg-manager) [![Build aarch64](https://github.com/color-off/awgm-xhttpd-acl/actions/workflows/build.yml/badge.svg)](https://github.com/color-off/awgm-xhttpd-acl/actions/workflows/build.yml)

awgm-xhttpd-acl — гранулярный `LD_PRELOAD`-фильтр (ACL по IP/CIDR, портам и протоколам) для VLESS-сервера `awgm-xhttpd` из проекта [hoaxisr/awg-manager](https://github.com/hoaxisr/awg-manager), позволяющий точечно ограничить доступ к локальным ресурсам при использовании сервера VLESS в **AWG-Manager** (версии >= 2.21.0).

Отдельный респект разработчикам AWG-Manager.

> **Ограничение и область применения**
> * Это личный пример конфигурации для роутера **Netcraze NC-1012**.
> * По умолчанию даёт доступ к локальным доменным именам **CrazeDNS** (роутер выступает в качестве обратного прокси для локальной сети), ограничивая всё остальное.
> * Проект является временным решением до появления нативных правил ACL в самом AWG-Manager, *желательно в UI*.
> * Самостоятельный репозиторий (не форк), не связанный с авторами [hoaxisr/awg-manager](https://github.com/hoaxisr/awg-manager).
> * Предоставляется «как есть» (AS IS) — используйте на свой страх и риск.

---

## Зачем это нужно

В нативном `awgm-xhttpd` доступ клиентов VLESS к локальной сети регулируется бинарным переключателем `allow_private`:

| Режим в AWG-Manager | Поведение |
| --- | --- |
| **«LAN закрыт»** (`allow_private=0`) | Блокируются все частные, локальные и служебные диапазоны IPv4/IPv6 (включая внутренние адреса CrazeDNS `198.51.100.0/24`). |
| **«LAN открыт»** (`allow_private=1`) | Открывается доступ ко всей локальной сети, loopback роутера (`127.0.0.0/8`, `::1`) и всем портам локальных хостов. |

`awgm-xhttpd-acl` позволяет оставить в панели режим **«LAN открыт»**, но вернуть строгую политику блокировки (паритет 1-в-1 с `allow_private=0` в `sniff_and_dial.c`), открыв доступ **только к явно перечисленным хостам, портам и протоколам** (например, конкретному адресу CrazeDNS или локальному HTTPS-серверу).

## Принцип работы

![Принцип работы awgm-xhttpd-acl](docs/images/work.jpg)

1. Оригинальный `/opt/bin/awgm-xhttpd` переименовывается в `/opt/bin/awgm-xhttpd.bin`, а на его место ставится shell-обёртка:
   ```sh
   exec env LD_PRELOAD=/opt/lib/xhttpd_acl.so /opt/bin/awgm-xhttpd.bin "$@"
   ```
2. `exec` сохраняет PID и контекст процесса — веб-панель AWG-Manager и горячий `reload` пользователей продолжают работать штатно.
3. Библиотека `xhttpd_acl.so` перехватывает исходящие `connect()`, `sendto()` и `sendmsg()`, сверяя назначение с `/opt/etc/xhttpd_acl.conf`.
4. **Загрузка при старте (lock-free):** `/opt/etc/xhttpd_acl.conf` читается один раз при запуске `awgm-xhttpd` без мьютексов и дисковых проверок на трафике; после правки правил достаточно перезапустить VLESS в панели AWG-Manager (перекомпиляция не нужна).
5. **Безопасность и маршрутизация:** при отсутствии, нечитаемости или пустом списке `PROTECT` в конфиге срабатывает режим *fail-closed* с разовой диагностической записью причины в `/tmp/xhttpd_acl.log`; пул FakeIP `198.18.0.0/15` (`fircd` / AWGM Route) и локальные DNS-сокеты `127.0.0.1:53`, `127.0.0.1:3553` продолжают работать штатно.

## Синтаксис правил (`/opt/etc/xhttpd_acl.conf`)

Правила проверяются сверху вниз (первое совпадение побеждает):

```ini
# Формат: [ALLOW|DENY] <IP[/CIDR]>[:<PORT|PORT1-PORT2|*>][/<TCP|UDP|ANY>]
127.0.0.1:53/ANY                  # Системный DNS (ndnproxy)
127.0.0.1:3553/ANY                # AWGM Route DNS (fircd)

198.51.100.10:443/TCP             # Пример: доступ к локальному домену CrazeDNS по HTTPS
192.168.1.100:443/TCP             # Пример: доступ только к 443/TCP локального хоста
DENY  192.168.1.100:22/TCP        # Явный запрет (размещать выше более широких ALLOW)
```

Полный шаблон со списком защищённых подсетей `PROTECT`, `BLOCK_IPV6_LOCAL` и параметром `LOG` находится в [`config/xhttpd_acl.conf.example`](config/xhttpd_acl.conf.example).

## Совместимость

* **Проверено на:** Netcraze NC-1012 (KeeneticOS / Netcraze), Entware `aarch64-k3.10` (`glibc 2.27`), **AWG-Manager ≥ 2.21.0**, `awgm-xhttpd 1.0.0-c`.
* **Ограничение (`LD_PRELOAD`):** работает только с динамически слинкованным бинарником `awgm-xhttpd` (проверяется через `/proc/<PID>/maps` на Этапе 0).
* **Ограничение (`mode=socks`):** полная фильтрация обеспечивается в режимах `mode=router`, `direct` и `interface`. В `mode=socks` при `allow_private=1` демон `awgm-xhttpd` отправляет `127.0.0.0/8`, `198.51.100.0/24` (CrazeDNS), `169.254.0.0/16`, `0.0.0.0/8` и локальный IPv6 внутрь SOCKS5-туннеля (`127.0.0.1:1099`) в обход `LD_PRELOAD`.

## Структура репозитория

```text
awgm-xhttpd-acl/
├── .github/workflows/build.yml   # Автосборка xhttpd_acl-aarch64.so (Ubuntu 18.04 / glibc 2.27)
├── config/
│   └── xhttpd_acl.conf.example   # Шаблон ACL-правил (ASCII для BusyBox/Entware)
├── docs/
│   ├── INSTALL.md                # Установка с нуля, сборка (Releases / Docker / роутер) и проверка
│   └── UPDATE.md                 # Порядок обновления AWG-Manager без потери фильтрации
├── scripts/
│   ├── rewrap.sh                 # Безопасная установка и восстановление обёртки
│   └── uninstall.sh              # Полный откат к оригинальному бинарнику
├── src/
│   └── xhttpd_acl.c              # Исходный код библиотеки LD_PRELOAD
├── .gitignore
├── LICENSE                       # MIT License
├── README.md
└── README_EN.md
```

## Размещение файлов на роутере

### Рабочие файлы (Entware `/opt`)

```text
/opt/
├── bin/
│   ├── awgm-xhttpd               # Shell-обёртка (755): запускает .bin с LD_PRELOAD
│   └── awgm-xhttpd.bin           # Оригинальный бинарник AWG-Manager (переименован rewrap.sh)
├── etc/
│   └── xhttpd_acl.conf           # Активные правила ACL (644, загрузка при старте процесса)
├── lib/
│   └── xhttpd_acl.so             # Библиотека перехвата LD_PRELOAD (755)
└── root/
    ├── xhttpd_acl_rewrap.sh      # Скрипт установки/восстановления обёртки (755)
    └── xhttpd_acl_uninstall.sh   # Скрипт полного отката (755)

/tmp/
└── xhttpd_acl.log                # Диагностический лог в RAM (при LOG 1/2 или разовый fail-closed, до 256 КБ)
```

### Резервные копии (бэкапы)

```text
/opt/root/xhttpd_backup/
└── awgm-xhttpd                   # Резервная копия оригинального бинарника AWG-Manager
```

* Создаётся на Этапе 0 и автоматически обновляется при каждом запуске `xhttpd_acl_rewrap.sh` после обновления пакета `awg-manager`.
* При откате (`xhttpd_acl_uninstall.sh`) оригинал восстанавливается из этого каталога, а сама копия остаётся на диске как страховка (удаляется вручную при необходимости: `rm -rf /opt/root/xhttpd_backup`).

### Временное ПО и файлы (только при сборке на роутере — Способ C)

Если выбран **Способ C** из [`docs/INSTALL.md`](docs/INSTALL.md) (компиляция непосредственно на роутере без GitHub Releases и Docker), на время сборки устанавливаются и **полностью удаляются после компиляции** (~150–200 МБ):

* **Пакеты Entware (`opkg`):** `gcc` и все его зависимости — список до/после фиксируется в `/tmp/opkg_before_gcc.txt` и `/tmp/opkg_after_gcc.txt`, после сборки все добавленные пакеты удаляются циклом `comm -13 ... | opkg remove --force-depends`.
* **Заголовки и временные файлы:** `/opt/include/` (распакованный `include.tar.gz` ветки `aarch64-k3.10`), `/tmp/include.tar.gz`, `/tmp/xhttpd_acl.c` и списки `/tmp/opkg_*_gcc.txt`.
* При **быстром развёртывании** (`scripts/install.sh`), **Способе A** (GitHub Releases) или **Способе B** (Docker) компилятор и заголовки на роутер **не устанавливаются** (0 МБ).

## Установка и сопровождение

* **[Полная инструкция по установке, сборке и проверке →](docs/INSTALL.md)**
* **[Обновление AWG-Manager без потери фильтрации →](docs/UPDATE.md)**

Краткая последовательность после подготовки `/opt/etc/xhttpd_acl.conf` и `/opt/lib/xhttpd_acl.so`:

```sh
chmod 755 /opt/root/xhttpd_acl_rewrap.sh /opt/root/xhttpd_acl_uninstall.sh
/opt/root/xhttpd_acl_rewrap.sh
```

### Быстрое развёртывание (одной командой)

После публикации релиза с `xhttpd_acl-aarch64.so` (тег `v1.0.0`) выполните на роутере по SSH:

```sh
curl -fsSL https://raw.githubusercontent.com/color-off/awgm-xhttpd-acl/main/scripts/install.sh | sh
```

### Быстрый откат

```sh
/opt/root/xhttpd_acl_uninstall.sh
```

После отката перезапустите VLESS в веб-интерфейсе AWG-Manager и при необходимости верните режим **«LAN закрыт»**.

---

## Заметка о разработке

В условиях ограниченного времени для реверс-инжиниринга, написания кода и подготовки документации используется ИИ, что позволяет ускорить разработку и упростить поддержку проекта.

## Лицензия

Проект распространяется под лицензией [MIT](LICENSE).
