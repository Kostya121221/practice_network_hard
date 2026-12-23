import concurrent.futures
import contextlib
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import tempfile
import threading
import time


ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / "build" / "taskserver"
CLIENT = ROOT / "build" / "taskctl"
HEADER = struct.Struct("!4sBBHQI")
HELLO, AUTH, PING, QUIT = 1, 2, 3, 4
CREATE, GET, LIST, START, COMPLETE, FAIL, CANCEL, STATS = range(0x101, 0x109)
TOKEN = "учебный-ключ"
WRONG = "чужой-ключ"


def short(text):
    data = text.encode("utf-8")
    return struct.pack("!H", len(data)) + data


def frame(command, ident, data=b"", kind=1):
    return HEADER.pack(b"TSK1", 1, kind, command, ident, len(data)) + data


def exact(sock, size):
    data = bytearray()
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise AssertionError("Соединение закрыто посреди кадра")
        data.extend(part)
    return bytes(data)


def response(sock, command, ident, kind=2):
    magic, version, received, code, number, length = HEADER.unpack(exact(sock, 20))
    assert (magic, version, received, code, number) == (b"TSK1", 1, kind, command, ident)
    assert length <= 1048576
    return exact(sock, length)


def ask(sock, command, data=b"", ident=10, error=None):
    sock.sendall(frame(command, ident, data))
    reply = response(sock, command, ident, 3 if error is not None else 2)
    if error is not None:
        code, length = struct.unpack_from("!HH", reply)
        assert code == error and length == len(reply) - 4, (code, error)
        assert reply[4:].decode("utf-8")
        check_secrets(reply)
    return reply


def create_data(title, priority):
    data = title.encode()
    return short("учёба") + bytes([priority]) + struct.pack("!I", len(data)) + data


def create(sock, title, priority):
    reply = ask(sock, CREATE, create_data(title, priority))
    assert len(reply) == struct.unpack_from("!H", reply)[0] + 2
    return reply[2:].decode()


def check_task(data, ident, title, priority, status, error=""):
    text = title.encode()
    prefix = short(ident) + short("учёба") + struct.pack("!I", len(text)) + text
    assert data.startswith(prefix)
    level, state, created, updated = struct.unpack_from("!BBQQ", data, len(prefix))
    assert (level, state) == (priority, status)
    assert 0 < created <= updated <= int(time.time() * 1000) + 1000
    assert data[len(prefix) + 18:] == short(error)


def connect(addr):
    return socket.create_connection(addr, timeout=5)


@contextlib.contextmanager
def ready(addr):
    with connect(addr) as sock:
        assert ask(sock, HELLO, b"\x01") == b"\x01"
        yield sock


def check_secrets(data):
    for key in (TOKEN, WRONG):
        assert key.encode() not in data, "Токен попал в вывод"


def client(addr, *args, token=None, commands="", success=True):
    env = dict(os.environ, TASKCTL_SERVER=f"{addr[0]}:{addr[1]}")
    env.pop("TASKCTL_TOKEN", None)
    if token:
        env["TASKCTL_TOKEN"] = token
    result = subprocess.run([CLIENT, *args], env=env, input=commands.encode(),
                            capture_output=True, timeout=8)
    check_secrets(result.stdout + result.stderr)
    assert (result.returncode == 0) == success, result.stderr.decode()
    return result.stdout.decode(), result.stderr.decode()


@contextlib.contextmanager
def server(directory, *options):
    with socket.socket() as reserve:
        reserve.bind(("127.0.0.1", 0))
        addr = reserve.getsockname()
    with tempfile.TemporaryFile() as logs:
        proc = subprocess.Popen(
            [SERVER, "--listen", f"{addr[0]}:{addr[1]}",
             "--data", directory / "tasks.db", *options],
            stdout=logs, stderr=logs,
        )
        try:
            deadline = time.monotonic() + 6
            while True:
                try:
                    with connect(addr):
                        break
                except OSError:
                    if proc.poll() is not None or time.monotonic() >= deadline:
                        raise AssertionError("Сервер не запустился")
                    time.sleep(0.03)
            yield addr, proc
            if proc.poll() is None:
                proc.terminate()
            assert proc.wait(timeout=8) == 0
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            logs.seek(0)
            check_secrets(logs.read())


def test_frames(directory):
    with server(directory, "--client-timeout", "900") as (addr, _):
        with connect(addr) as slow:
            hello = frame(HELLO, 1, b"\x01")
            slow.sendall(hello[:5])
            with ready(addr) as other:
                assert ask(other, PING) == b""
            for byte in hello[5:]:
                slow.sendall(bytes([byte]))
            assert response(slow, HELLO, 1) == b"\x01"

            # Весь кадр идёт дольше 900 мс, паузы между кусками короче.
            request = frame(CREATE, 2, create_data("Файл\n№ 1", 0))
            for pos in range(0, len(request), 6):
                slow.sendall(request[pos:pos + 6])
                time.sleep(0.15)
            task = response(slow, CREATE, 2)
            assert task == short("task-1")
            slow.sendall(frame(GET, 3, task) + frame(STATS, 4) + frame(PING, 5))
            check_task(response(slow, GET, 3), "task-1", "Файл\n№ 1", 0, 1)
            assert struct.unpack("!6QBB", response(slow, STATS, 4)) == (1, 1, 0, 0, 0, 0, 1, 0)
            assert response(slow, PING, 5) == b""
            assert slow.recv(1) == b""

        with connect(addr) as broken:
            broken.sendall(hello[:5])
        with ready(addr) as sock:
            sock.sendall(frame(GET, 6, task)[:-1])
            sock.shutdown(socket.SHUT_WR)
            assert response(sock, GET, 6, 3)[:2] == b"\x00\x01"
        with connect(addr) as sock:
            sock.sendall(b"????" + frame(PING, 1)[4:])
            assert sock.recv(1) == b""
        for version, kind, code in [(2, 1, 2), (1, 0, 1)]:
            with connect(addr) as sock:
                sock.sendall(HEADER.pack(b"TSK1", version, kind, PING, 7, 0))
                assert response(sock, PING, 7, 3)[:2] == struct.pack("!H", code)
        with ready(addr) as sock:
            assert ask(sock, PING) == b""
            text = "я" * 33000
            task = create(sock, text, 100)
            check_task(ask(sock, GET, short(task)), task, text, 100, 1)


def test_errors(directory):
    with server(directory) as (addr, _), connect(addr) as sock:
        _, err = client(addr, "stats", token=TOKEN, success=False)
        assert "Ошибка 11:" in err
        for command in (AUTH, PING, STATS, QUIT):
            ask(sock, command, error=11)
        ask(sock, HELLO, b"", error=11)
        ask(sock, HELLO, b"\x01\x00", error=11)
        ask(sock, HELLO, b"\x02", error=2)
        assert ask(sock, HELLO, b"\x01", ident=2**64 - 1) == b"\x01"
        sock.sendall(frame(PING, 3, kind=2))
        assert response(sock, PING, 3, 3)[:2] == b"\x00\x01"
        for command, data, error in [
            (HELLO, b"\x01", 11), (AUTH, short(TOKEN), 11), (0xffff, b"", 3),
            (GET, short("нет"), 6), (GET, b"\x00\x01\xff", 10), (GET, short(""), 11),
            (LIST, b"\x02", 11), (LIST, b"\x01\x06", 11), (LIST, b"\x01", 11),
            (CREATE, create_data("", 101), 11), (CREATE, create_data("", 1)[:-1], 11),
            (PING, b"!", 11), (QUIT, b"!", 11), (START, b"", 8),
        ]:
            ask(sock, command, data, error=error)
        assert ask(sock, PING) == b""
        assert ask(sock, QUIT) == b""
        assert sock.recv(1) == b""


def race(addr, expected):
    barrier = threading.Barrier(2, timeout=5)

    def start(ident):
        with ready(addr) as worker:
            barrier.wait()
            worker.sendall(frame(START, ident))
            magic, ver, kind, cmd, number, length = HEADER.unpack(exact(worker, 20))
            assert (magic, ver, cmd, number) == (b"TSK1", 1, START, ident)
            result = exact(worker, length)
            if kind == 3:
                assert result[:2] == b"\x00\x08"
            else:
                assert kind == 2
                assert result.startswith(short(expected))
            return kind

    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        assert sorted(pool.map(start, [11, 12])) == [2, 3]


def test_open(directory):
    with server(directory, "--mode", "open") as (addr, proc):
        with ready(addr) as sock:
            first = create(sock, "Первое", 95)
            second = create(sock, "Второе", 95)
            cancelled = create(sock, "Отмена", 100)
            ask(sock, COMPLETE, short(first), error=7)
            check_task(ask(sock, CANCEL, short(cancelled)), cancelled, "Отмена", 100, 5)
            queued = ask(sock, LIST, b"\x01\x01")
            records = ask(sock, GET, short(first)) + ask(sock, GET, short(second))
            assert queued == struct.pack("!I", 2) + records
            check_task(ask(sock, START), first, "Первое", 95, 2)
            check_task(ask(sock, COMPLETE, short(first)), first, "Первое", 95, 3)
            assert struct.unpack("!6QBB", ask(sock, STATS)) == (3, 1, 0, 1, 0, 1, 1, 95)
            race(addr, second)
            check_task(ask(sock, GET, short(second)), second, "Второе", 95, 2)
            failed = ask(sock, FAIL, short(second) + short("Ошибка"))
            check_task(failed, second, "Второе", 95, 4, "Ошибка")
            running = create(sock, "В работе", 100)
            waiting = create(sock, "В очереди", 10)
            current = ask(sock, START)
            check_task(current, running, "В работе", 100, 2)
            proc.send_signal(signal.SIGTERM)
            assert sock.recv(1) == b""

    with server(directory) as (addr, proc), ready(addr) as sock:
        assert struct.unpack("!6QBB", ask(sock, STATS)) == (5, 1, 1, 1, 1, 1, 1, 10)
        assert ask(sock, GET, short(running)) == current
        assert ask(sock, GET, short(second)) == failed
        check_task(ask(sock, START), waiting, "В очереди", 10, 2)
        ask(sock, START, error=8)
        assert create(sock, "Новое", 50) == "task-6"
        proc.send_signal(signal.SIGINT)
        assert sock.recv(1) == b""


def test_protected(directory):
    tokens = directory / "tokens.txt"
    tokens.write_bytes(f"# комментарий\r\n\r\n{TOKEN}\r\nрезерв\r\n".encode())
    with server(directory, "--mode", "protected", "--token-file", tokens,
                "--log-level", "debug") as (addr, _):
        with ready(addr) as sock:
            ask(sock, STATS, error=4)
            assert ask(sock, PING) == b""
            for _ in range(3):
                ask(sock, AUTH, short(WRONG), error=5)
            assert sock.recv(1) == b""
        with ready(addr) as sock, ready(addr) as guest:
            ask(sock, AUTH, b"\x00\x01\xff", error=10)
            ask(sock, AUTH, short(WRONG), error=5)
            assert ask(sock, AUTH, short("резерв")) == b""
            assert struct.unpack("!6QB", ask(sock, STATS)) == (0, 0, 0, 0, 0, 0, 0)
            ask(sock, AUTH, short(TOKEN), error=11)
            ask(sock, HELLO, b"\x01", error=11)
            ask(guest, CREATE, create_data("Нет доступа", 1), error=4)
            assert ask(guest, QUIT) == b""
        _, err = client(addr, "stats", success=False)
        assert "Ошибка 4:" in err
        _, err = client(addr, "--debug", "auth", token=WRONG, success=False)
        assert "Ошибка 5:" in err
        out, err = client(addr, "--debug", "--token-file", tokens, "auth", token=WRONG)
        assert "успешна" in out and "request_id=" in err
        out, _ = client(addr, "stats", token=TOKEN)
        assert "Всего: 0" in out
        out, err = client(addr, "--token-file", tokens, "shell", commands=(
            'create --type report --priority 70 --payload "Сдать отчёт"\n'
            'list --status queued\nstart-next\ncomplete task-1\nstats\nquit\n'))
        assert not err and "Данные: Сдать отчёт" in out
        assert "Статус: running" in out and "Завершены: 1" in out
        _, err = client(addr, "--server", f"{addr[0]}:{addr[1]}", "get", "missing",
                        token=TOKEN, success=False)
        assert "Ошибка 6:" in err


def test_limit(directory):
    with server(directory, "--max-payload", "62") as (addr, _):
        with connect(addr) as sock:
            sock.sendall(HEADER.pack(b"TSK1", 1, 1, CREATE, 34, 63))
            assert response(sock, CREATE, 34, 3)[:2] == b"\x00\x09"
            assert sock.recv(1) == b""
        with ready(addr) as sock:
            ask(sock, CREATE, create_data("x" * 19, 70), error=9)
            assert struct.unpack("!6QB", ask(sock, STATS))[0] == 0
            task = create(sock, "x" * 18, 70)
            assert len(ask(sock, GET, short(task))) == 62
            ask(sock, LIST, b"\x00", error=9)
            running = ask(sock, START)
            ask(sock, FAIL, short(task) + short("Ошибка"), error=9)
            assert ask(sock, GET, short(task)) == running


def test_restart_limit(directory):
    with server(directory) as (addr, _), ready(addr) as sock:
        small = create(sock, "x", 10)
        big = create(sock, "x" * 100, 99)
        size = len(ask(sock, GET, short(big)))

    state = directory / "tasks.db"
    before = state.read_bytes()
    error = bad_config(directory, "--max-payload", str(size - 1))
    assert "--max-payload" in error and str(size) in error
    assert state.read_bytes() == before

    with server(directory, "--max-payload", str(size)) as (addr, _), ready(addr) as sock:
        check_task(ask(sock, START), big, "x" * 100, 99, 2)
        check_task(ask(sock, START), small, "x", 10, 2)


def test_shutdown(directory):
    with server(directory, "--shutdown-timeout", "50") as (addr, proc):
        with ready(addr) as slow, ready(addr) as other:
            slow.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            task = create(other, "x" * 131072, 80)
            # Клиент запрашивает больше данных, чем помещается в буфер TCP.
            slow.sendall(b"".join(frame(GET, i, short(task)) for i in range(80)))
            assert exact(slow, 20)[:4] == b"TSK1"
            assert ask(other, PING) == b""
            other.sendall(frame(START, 1)[:5])
            state = directory / "tasks.db"
            state.rename(directory / "before-stop.db")
            proc.terminate()
            assert proc.wait(timeout=4) == 0
            assert state.read_bytes() == (directory / "before-stop.db").read_bytes()

    with server(directory) as (addr, _), ready(addr) as sock:
        check_task(ask(sock, START), task, "x" * 131072, 80, 2)


def test_storage(directory):
    state = directory / "tasks.db"
    with server(directory) as (addr, _), ready(addr) as sock:
        task = create(sock, "Проверка", 60)
        before = state.read_bytes()
        # Каталог на месте файла мешает rename даже при запуске от root.
        state.rename(directory / "copy.db")
        state.mkdir()
        try:
            ask(sock, START, error=12)
            check_task(ask(sock, GET, short(task)), task, "Проверка", 60, 1)
            assert not list(directory.glob("tasks.db.tmp.*"))
        finally:
            state.rmdir()
            (directory / "copy.db").rename(state)
        assert state.read_bytes() == before
        check_task(ask(sock, START), task, "Проверка", 60, 2)

    body = state.read_bytes()
    state.write_bytes(b"X" + body[1:])
    bad_config(directory)
    assert state.read_bytes() == b"X" + body[1:]


def bad_config(directory, *options):
    result = subprocess.run([SERVER, "--data", directory / "tasks.db", *options],
                            capture_output=True, timeout=5)
    assert result.returncode > 0 and result.stderr
    assert "Сервер слушает" not in result.stdout.decode()
    check_secrets(result.stdout + result.stderr)
    return result.stderr.decode()


def test_config(directory):
    empty = directory / "empty.txt"
    empty.write_bytes(b"# comment\n\n")
    for args in [
        ("--mode", "protected"), ("--mode", "protected", "--token-file", empty),
        ("--mode", "invalid"), ("--listen", "127.0.0.1:65536"),
        ("--client-timeout", "0"), ("--shutdown-timeout", "-1"),
        ("--max-payload", "4294967296"), ("--max-payload", "3"),
        ("--log-level", "all"), ("--data", directory),
    ]:
        bad_config(directory, *args)
    assert not list(directory.glob("tasks.db*"))
    state = directory / "tasks.db"
    state.write_bytes(TOKEN.encode())
    alias = directory / "same-file"
    os.link(state, alias)
    error = bad_config(directory, "--mode", "protected", "--token-file", alias)
    assert "разные файлы" in error
    assert state.read_bytes() == TOKEN.encode()


def test_shell(directory):
    with server(directory) as (addr, _):
        out, err = client(addr, "shell", commands=(
            'create --payload "" --priority 0 --type test\n'
            'create --type report --payload "Текст с пробелами" --priority 100\n'
            'get "task-1\n'
            'start-next\nfail task-2 --error "Нет файла"\n'
            'cancel task-1\nstats\n'))
        assert "незакрытая кавычка" in err
        assert "С ошибкой: 1" in out and "Отменены: 1" in out
        with ready(addr) as sock:
            data = ask(sock, GET, short("task-1"))
            assert data.startswith(short("task-1") + short("test") + b"\0\0\0\0\0\x05")
        _, err = client(addr, "create", "--type", "test", "--priority", "0",
                        "--priority", "1", success=False)
        assert "Ошибка 11:" in err
    with server(directory) as (addr, _):
        out, _ = client(addr, "list", "--status", "failed")
        assert "Текст с пробелами" in out and "Ошибка: Нет файла" in out
        assert "task-1" not in out


def test_client_bytes(directory):
    # Проверяем байты настоящего клиента без участия серверного кодека.
    task = short("task-1")
    record = task + short("email") + b"\x00\x00\x00\x04send\x46"
    times = struct.pack("!QQ", 1, 2)
    queued = record + b"\x01" + times + short("")
    running = record + b"\x02" + times + short("")
    failed = record + b"\x04" + times + short("сбой")
    cases = [
        (HELLO, b"\x01", b"\x01"), (AUTH, short(TOKEN), b""), (PING, b"", b""),
        (CREATE, b"\x00\x05email\x46\x00\x00\x00\x04send", task),
        (GET, task, queued), (LIST, b"\x00", b"\x00\x00\x00\x01" + queued),
        (LIST, b"\x01\x04", b"\0\0\0\0"), (START, b"", running),
        (FAIL, task + short("сбой"), failed),
        (COMPLETE, task, record + b"\x03" + times + short("")),
        (CANCEL, task, record + b"\x05" + times + short("")),
        (STATS, b"", struct.pack("!6QB", 1, 0, 0, 0, 1, 0, 0)), (QUIT, b"", b""),
    ]
    commands = ("ping\ncreate --type email --priority 70 --payload send\n"
                "get task-1\nlist\nlist --status failed\nstart-next\n"
                "fail task-1 --error сбой\ncomplete task-1\ncancel task-1\nstats\nquit\n")
    with socket.socket() as listener, concurrent.futures.ThreadPoolExecutor(1) as pool:
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(5)
        addr = listener.getsockname()
        future = pool.submit(client, addr, "shell", token=TOKEN, commands=commands)
        with listener.accept()[0] as sock:
            sock.settimeout(5)
            for ident, (cmd, request, reply) in enumerate(cases, 1):
                expected = frame(cmd, ident, request)
                assert exact(sock, len(expected)) == expected, (cmd, ident)
                sock.sendall(frame(cmd, ident, reply, kind=2))
        out, err = future.result()
        assert "Ошибка: сбой" in out and not err
        for bad_reply in [frame(HELLO, 9, b"\x01", 2), frame(PING, 1, b"", 2), None]:
            future = pool.submit(client, addr, "--timeout-ms", "500", "ping", success=False)
            with listener.accept()[0] as sock:
                sock.settimeout(5)
                assert exact(sock, 21) == frame(HELLO, 1, b"\x01")
                if bad_reply:
                    sock.sendall(bad_reply)
                _, err = future.result(timeout=4)
                reason = "не соответствует" if bad_reply else "время ожидания"
                assert reason in err


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Для тестов запустите Python без оптимизации.")
    for test in (test_frames, test_errors, test_open, test_protected, test_limit,
                 test_restart_limit, test_shutdown, test_storage, test_config,
                 test_shell, test_client_bytes):
        with tempfile.TemporaryDirectory() as tmp:
            test(Path(tmp))
            print(test.__name__, "OK", flush=True)
    print("Сетевые проверки прошли.")
