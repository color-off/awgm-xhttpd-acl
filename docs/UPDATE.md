# Действия при обновлении AWG-Manager

### Что происходит во время обновления

При обновлении пакета `awg-manager` (через веб-интерфейс или `opkg upgrade`):
* **Перезаписывается:** `/opt/bin/awgm-xhttpd` (наш скрипт-обёртка заменяется новым бинарником из пакета).
* **Сохраняются без изменений:**
  * `/opt/lib/xhttpd_acl.so` — скомпилированная библиотека фильтрации;
  * `/opt/etc/xhttpd_acl.conf` — ваши правила ACL;
  * `/opt/root/xhttpd_acl_rewrap.sh` — скрипт восстановления обёртки.

> **Важно по безопасности:** сразу после обновления пакета и до повторного запуска обёртки VLESS может запуститься в режиме «LAN открыт» **без активного фильтра LD_PRELOAD**. Поэтому перед обновлением рекомендуется остановить VLESS.

---

### Пошаговый порядок обновления

#### Шаг 1. Подготовка (до нажатия «Обновить»)

1. В веб-интерфейсе **AWG-Manager** откройте вкладку **Серверы → VLESS** и нажмите **«Остановить»**.
2. Выполните обновление **AWG-Manager** штатным способом (через интерфейс панели или `opkg update && opkg upgrade awg-manager`).

#### Шаг 2. Проверка совместимости нового бинарника

После завершения обновления подключитесь к роутеру по SSH и убедитесь, что новый `awgm-xhttpd` по-прежнему динамически слинкован с libc:

```sh
ls -la /opt/bin/awgm-xhttpd*
LD_PRELOAD=/opt/lib/xhttpd_acl.so /opt/bin/awgm-xhttpd -version
```

**Как оценить результат:**
* Вывелась версия (`awgm-xhttpd ...`, например `awgm-xhttpd 1.0.0-c`) **без** ошибок `cannot be preloaded` / `undefined symbol` — всё совместимо, переходите к Шагу 3.
* Появилась ошибка `ld.so` (например, обновилась glibc или изменились символы) — пересоберите `/opt/lib/xhttpd_acl.so` по инструкции из `docs/INSTALL.md` (Этап 2).
* Если позже на Шаге 4 файл `/opt/lib/xhttpd_acl.so` не появится в `/proc/.../maps` — возможно, разработчики перевели `awgm-xhttpd` на статическую линковку (или уже добавили встроенные ACL в саму панель — проверьте changelog релиза).

#### Шаг 3. Восстановление обёртки

Запустите сохранённый скрипт (он автоматически обновит бэкап новым бинарником, переименует его в `awgm-xhttpd.bin` и вернёт скрипт-обёртку):

```sh
/opt/root/xhttpd_acl_rewrap.sh
```

Если скрипт не копировался на роутер, выполните эквивалентный блок вручную:

```sh
if [ "$(wc -c < /opt/bin/awgm-xhttpd)" -gt 10000 ]; then
    mkdir -p /opt/root/xhttpd_backup
    cp -a /opt/bin/awgm-xhttpd /opt/root/xhttpd_backup/awgm-xhttpd
    mv /opt/bin/awgm-xhttpd /opt/bin/awgm-xhttpd.bin
    cat << 'EOF' > /opt/bin/awgm-xhttpd.new
#!/opt/bin/sh
exec env LD_PRELOAD=/opt/lib/xhttpd_acl.so /opt/bin/awgm-xhttpd.bin "$@"
EOF
    chmod 755 /opt/bin/awgm-xhttpd.new
    mv -f /opt/bin/awgm-xhttpd.new /opt/bin/awgm-xhttpd
fi
/opt/bin/awgm-xhttpd -version
```

#### Шаг 4. Запуск VLESS и проверка

1. Запустите VLESS в веб-интерфейсе **AWG-Manager**.
2. Проверьте, что библиотека загружена в память нового процесса:

```sh
PID=$(pidof awgm-xhttpd.bin)
echo "PID: $PID"
grep xhttpd_acl /proc/$PID/maps
```

В выводе должны присутствовать строки `/opt/lib/xhttpd_acl.so`.

3. Сверьте `/tmp/awgm-xhttpd.conf` — не появились ли в новой версии новые локальные порты (например, новый `dns_proxy_port` или `socks_port`), которые нужно разрешить в `/opt/etc/xhttpd_acl.conf`:

```sh
grep -E '^(mode|dns_proxy_|socks_|allow_private)' /tmp/awgm-xhttpd.conf
```

4. При необходимости временно включите `LOG 1` в `/opt/etc/xhttpd_acl.conf` и перезапустите VLESS, убедитесь по `/tmp/xhttpd_acl.log`, что разрешённый адрес работает, а локальная сеть блокируется, затем верните `LOG 0`, снова перезапустите VLESS и удалите `/tmp/xhttpd_acl.log`.

---

### Если после обновления вышло официальное решение от разработчиков

Как только в **AWG-Manager** появится встроенная настройка исключений LAN для VLESS:

1. Удалите эту заглушку командой:

```sh
/opt/root/xhttpd_acl_uninstall.sh
```

2. Перезапустите VLESS в панели и настройте правила доступа штатными средствами **AWG-Manager**.
