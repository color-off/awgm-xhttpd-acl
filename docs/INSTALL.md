# Инструкция по установке awgm-xhttpd-acl

> **Важно:** перед началом убедитесь, что в веб-интерфейсе **AWG-Manager** для VLESS включён режим **«LAN открыт»** (`allow_private=1`). Если оставить «LAN закрыт», сам демон `awgm-xhttpd` заблокирует локальные адреса раньше библиотеки `LD_PRELOAD`.

![Процесс внедрения, обновления и сопровождения](images/build.jpg)

---

### Быстрое развёртывание (одной командой)

Если в репозитории уже опубликован GitHub Release с собранным `xhttpd_acl-aarch64.so` (создаётся автоматически workflow `.github/workflows/build.yml` при пуше тега, например `v1.0.0`), выполните на роутере по SSH:

```sh
curl -fsSL https://raw.githubusercontent.com/color-off/awgm-xhttpd-acl/main/scripts/install.sh | sh
```

**Что делает `scripts/install.sh`:**
1. Проверяет архитектуру `aarch64` и наличие `/opt/bin/awgm-xhttpd`.
2. Атомарно скачивает с GitHub `scripts/rewrap.sh` и `scripts/uninstall.sh` в `/opt/root/xhttpd_acl_*.sh` и выставляет права `755`.
3. Скачивает шаблон `config/xhttpd_acl.conf.example` в `/opt/etc/xhttpd_acl.conf` (права `644`), **не перезаписывая** уже существующий конфиг.
4. Скачивает `xhttpd_acl-aarch64.so` из последнего GitHub Release в `/opt/lib/xhttpd_acl.so` (права `755`). Если релиз ещё не опубликован или загрузка не удалась, скрипт безопасно прерывается без изменения `/opt/bin/awgm-xhttpd` и выводит дальнейшие шаги.
5. Запускает `/opt/root/xhttpd_acl_rewrap.sh` (тест `LD_PRELOAD`, бэкап оригинала и установка обёртки).

> Для установки конкретной версии релиза или из другого репозитория можно передать переменные окружения, например: `curl -fsSL https://raw.githubusercontent.com/color-off/awgm-xhttpd-acl/main/scripts/install.sh | AWGM_ACL_TAG=v1.0.0 sh`.
> После первичной установки добавьте свои разрешённые `IP:PORT` в `/opt/etc/xhttpd_acl.conf` и перезапустите VLESS в веб-интерфейсе **AWG-Manager**.

Если релиза на GitHub ещё нет или вы предпочитаете ручную пошаговую установку — переходите к **Этапу 0** ниже.

---

### Этап 0. Аудит системы и резервное копирование

Выполните на роутере по SSH — на этом шаге работа VLESS не меняется, фиксируется исходное состояние и создаётся бэкап оригинального бинарника:

```sh
# 1. Проверяем процесс, динамическую линковку и архитектуру
PID=$(pidof awgm-xhttpd)
echo "PID: $PID"
grep '\.so' /proc/$PID/maps | awk '{print $6}' | sort -u
uname -m && uname -r
cat /opt/etc/opkg.conf
df -h /opt

# 2. Проверяем текущие файлы и сохраняем резервную копию оригинального бинарника
ls -la /opt/bin/awgm-xhttpd* 2>/dev/null
mkdir -p /opt/root/xhttpd_backup
if [ "$(wc -c < /opt/bin/awgm-xhttpd)" -gt 10000 ] && [ ! -f /opt/root/xhttpd_backup/awgm-xhttpd ]; then
    cp -a /opt/bin/awgm-xhttpd /opt/root/xhttpd_backup/awgm-xhttpd
fi
ls -la /opt/root/xhttpd_backup/
```

**На что смотреть перед продолжением:**
* В выводе `/proc/$PID/maps` должна присутствовать `libc-2.27.so` (динамическая линковка; если вывод пустой — бинарник статический и `LD_PRELOAD` не подойдёт).
* Архитектура `aarch64`, ветка Entware `aarch64-k3.10`.
* В `/opt/root/xhttpd_backup/awgm-xhttpd` лежит оригинальный бинарник (размер > 10 КБ).

---

### Этап 1. Создание конфига /opt/etc/xhttpd_acl.conf

Скопируйте `config/xhttpd_acl.conf.example` на роутер в `/opt/etc/xhttpd_acl.conf` (или создайте файл вручную) и раскомментируйте нужные правила доступа в разделе **ACCESS RULES**:

```sh
# Пример копирования с локальной машины на роутер (подставьте IP/порт SSH роутера)
scp -O config/xhttpd_acl.conf.example root@192.168.1.1:/opt/etc/xhttpd_acl.conf
```

Отредактируйте `/opt/etc/xhttpd_acl.conf` на роутере:
* В блоке `PROTECT` уже перечислены все частные и служебные IPv4-сети (паритет с `allow_private=0`), кроме пула FakeIP `198.18.0.0/15`.
* В блоке `ACCESS RULES` оставьте `127.0.0.1:53/ANY` и `127.0.0.1:3553/ANY` (необходимы самому `awgm-xhttpd` в `mode=router`) и добавьте ваши исключения в формате:

```text
192.168.1.100:443/TCP
```

* На время первичной проверки оставьте `LOG 1`.

**Проверка конфига:**

```sh
chmod 644 /opt/etc/xhttpd_acl.conf
grep -vE '^\s*(#|$)' /opt/etc/xhttpd_acl.conf
```

В выводе должны отобразиться активные строки `PROTECT`, `BLOCK_IPV6_LOCAL 1`, `LOG 1` и ваши правила доступа без битых символов.

---

### Этап 2. Получение или сборка /opt/lib/xhttpd_acl.so

Выберите один из трёх способов (компилятор нужен один раз — в дальнейшем все правила правятся только в `/opt/etc/xhttpd_acl.conf`).

#### Способ A. Готовый бинарник из GitHub Releases / Actions (0 МБ на роутере)

Если в репозитории настроен workflow `.github/workflows/build.yml`, скачайте собранный `xhttpd_acl-aarch64.so` из раздела **Releases** (или артефактов **Actions**) и перенесите на роутер:

```sh
scp -O xhttpd_acl-aarch64.so root@192.168.1.1:/opt/lib/xhttpd_acl.so.new
ssh root@192.168.1.1 'chmod 755 /opt/lib/xhttpd_acl.so.new && mv -f /opt/lib/xhttpd_acl.so.new /opt/lib/xhttpd_acl.so'
```

#### Способ B. Кросс-компиляция в Docker на любом Linux-хосте (0 МБ на роутере)

Образ `ubuntu:18.04` использует ту же `glibc 2.27`, что и Entware `aarch64-k3.10`. Выполняйте в корне клонированного репозитория:

```sh
docker run --rm -v "$PWD/src:/work" ubuntu:18.04 bash -c '
  export DEBIAN_FRONTEND=noninteractive &&
  apt-get update -qq &&
  apt-get install -y -qq gcc-aarch64-linux-gnu libc6-dev-arm64-cross &&
  aarch64-linux-gnu-gcc -shared -fPIC -O2 -Wall -Wextra \
    -o /work/xhttpd_acl.so /work/xhttpd_acl.c -ldl -lpthread
'

# Проверяем архитектуру и переносим библиотеку на роутер
file src/xhttpd_acl.so
scp -O src/xhttpd_acl.so root@192.168.1.1:/opt/lib/xhttpd_acl.so.new
ssh root@192.168.1.1 'chmod 755 /opt/lib/xhttpd_acl.so.new && mv -f /opt/lib/xhttpd_acl.so.new /opt/lib/xhttpd_acl.so'
rm -f src/xhttpd_acl.so
```

#### Способ C. Сборка прямо на роутере (с последующей очисткой ~150 МБ)

Используйте, если нет отдельного Linux-хоста с Docker и в `/opt` свободно не менее 150–200 МБ (требуется монтирование OPKG на USB-носитель, т.к. у встроенного хранилища роутера менее 100 МБ свободного пространства). Предварительно скопируйте `src/xhttpd_acl.c` в `/tmp/xhttpd_acl.c` на роутере:

```sh
# 1. Фиксируем список пакетов ДО установки gcc
opkg list-installed | awk '{print $1}' | sort > /tmp/opkg_before_gcc.txt

# 2. Устанавливаем gcc и заголовки Entware aarch64-k3.10
opkg update && opkg install gcc
if [ ! -f /opt/include/dlfcn.h ]; then
    mkdir -p /opt/include
    wget -qO- http://bin.entware.net/aarch64-k3.10/include/include.tar.gz | tar xvz -C /opt/include
fi

# 3. Компилируем во временный файл и атомарно заменяем
gcc -shared -fPIC -O2 -Wall -Wextra -o /opt/lib/xhttpd_acl.so.new /tmp/xhttpd_acl.c -ldl -lpthread 2>/dev/null || \
gcc -shared -fPIC -O2 -Wall -Wextra -o /opt/lib/xhttpd_acl.so.new /tmp/xhttpd_acl.c /opt/lib/libdl.so.2 /opt/lib/libpthread.so.0
chmod 755 /opt/lib/xhttpd_acl.so.new
mv -f /opt/lib/xhttpd_acl.so.new /opt/lib/xhttpd_acl.so
ls -la /opt/lib/xhttpd_acl.so

# 4. Удаляем всё, что установилось вместе с gcc, и освобождаем ~150 МБ
opkg list-installed | awk '{print $1}' | sort > /tmp/opkg_after_gcc.txt
for pkg in $(comm -13 /tmp/opkg_before_gcc.txt /tmp/opkg_after_gcc.txt); do
    opkg remove --force-depends "$pkg"
done
rm -rf /opt/include /tmp/xhttpd_acl.c /tmp/opkg_before_gcc.txt /tmp/opkg_after_gcc.txt
df -h /opt
```

---

### Этап 3. Тест загрузки и установка обёртки

Скопируйте вспомогательные скрипты на роутер:

```sh
scp -O scripts/rewrap.sh root@192.168.1.1:/opt/root/xhttpd_acl_rewrap.sh
scp -O scripts/uninstall.sh root@192.168.1.1:/opt/root/xhttpd_acl_uninstall.sh
ssh root@192.168.1.1 'chmod 755 /opt/root/xhttpd_acl_rewrap.sh /opt/root/xhttpd_acl_uninstall.sh'
```

Запустите скрипт установки обёртки на роутере:

```sh
/opt/root/xhttpd_acl_rewrap.sh
```

Скрипт сам:
1. Проверит наличие `/opt/lib/xhttpd_acl.so` и `/opt/etc/xhttpd_acl.conf`.
2. Выполнит безопасный тест `LD_PRELOAD=/opt/lib/xhttpd_acl.so ... -version` **до** подмены файла.
3. Обновит бэкап в `/opt/root/xhttpd_backup/awgm-xhttpd`.
4. Переименует оригинал в `/opt/bin/awgm-xhttpd.bin` и создаст обёртку `/opt/bin/awgm-xhttpd`.
5. Проверит корректность вывода `-version` через обёртку.

---

### Этап 4. Запуск, проверка фильтрации и отключение лога

1. Перезапустите VLESS в веб-интерфейсе **AWG-Manager** (Остановить → Запустить).
2. Убедитесь, что библиотека подгрузилась в память процесса:

```sh
grep xhttpd_acl /proc/$(pidof awgm-xhttpd.bin)/maps
```

В выводе должны появиться строки с `/opt/lib/xhttpd_acl.so`, статус VLESS в панели должен быть зелёным («Сервер запущен»), а включение/выключение любого устройства (горячий reload) не должно вызывать ошибку 500.

3. Проверьте работу правил по логу:

```sh
: > /tmp/xhttpd_acl.log
```

Сделайте с клиента VLESS тестовые запросы:
* к разрешённому адресу/порту из `xhttpd_acl.conf` — должен **открыться**;
* к запрещённому локальному порту или адресу (если клиент VLESS использует Bypass LAN для прямых IP, проверяйте через локальное доменное имя на неразрешённый порт) — должен **заблокироваться**;
* к любому внешнему сайту (включая домены через FakeIP 198.18.x.x) — должен **открыться**.

Проверьте лог:

```sh
cat /tmp/xhttpd_acl.log
```

В логе должны появиться соответствующие записи `ALLOW` и `BLOCK`.

4. После проверки отключите логирование, чтобы не писать на диск/RAM:
   * Отключите запись в конфиге:
     ```sh
     sed -i 's/^LOG .*/LOG 0/' /opt/etc/xhttpd_acl.conf
     ```
   * Перезапустите VLESS в веб-интерфейсе **AWG-Manager**, чтобы процесс применил `LOG 0`.
   * После перезапуска удалите старый файл лога:
     ```sh
     rm -f /tmp/xhttpd_acl.log
     ```

---

### Этап 5. Полный откат (Rollback)

```sh
/opt/root/xhttpd_acl_uninstall.sh
```

Затем перезапустите VLESS в панели **AWG-Manager** и при необходимости верните режим **«LAN закрыт»**.
