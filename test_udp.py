"""Run with: python test_udp.py path/to/telemetry"""
import json
import queue
import socket
import subprocess
import sys
import threading
import unittest

EXE = sys.argv.pop(1)


def packet(device, seq, alt=120):
    return json.dumps({"id": device, "seq": seq, "alt": alt}).encode()


class TelemetryTest(unittest.TestCase):
    def start(self, timeout_ms=10000):
        proc = subprocess.Popen([EXE, "0", str(timeout_ms)], stdout=subprocess.PIPE)
        self.events = queue.Queue()

        def read_events():
            for line in proc.stdout:
                self.events.put(line.decode("ascii").strip())

        reader = threading.Thread(target=read_events, daemon=True)
        reader.start()

        def stop():
            if proc.poll() is None:
                proc.kill()
            proc.wait(timeout=5)
            reader.join(timeout=2)
            proc.stdout.close()

        self.addCleanup(stop)
        ready = self.events.get(timeout=5).split()
        self.assertEqual(ready[0], "READY")
        self.client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(self.client.close)
        self.client.settimeout(2)
        self.client.connect(("127.0.0.1", int(ready[1])))

    def send(self, data, expected="OK"):
        self.client.send(data)
        self.assertEqual(self.client.recv(64).decode(), expected)

    def expect(self, line):
        self.assertEqual(self.events.get(timeout=4), line)

    def test_separate_sequences(self):
        self.start()
        self.send(packet("a", 7))
        self.send(packet("a", 7), "DUPLICATE")
        self.send(packet("a", 3), "STALE")
        self.send(packet("b", 3))
        self.send(packet("a", 8, 123.5))
        self.expect("ONLINE a 7 120")
        self.expect("ONLINE b 3 120")
        self.expect("UPDATE a 8 123.5")

    def test_invalid_packets_do_not_break_receive_loop(self):
        self.start()
        for data in (b"{", b"{}", packet("", 1), packet("a", -1), packet("a", 1.5),
                     packet("a", 1, None), packet("a", 1) + b"\0", b" " * 1025):
            with self.subTest(size=len(data)):
                self.send(data, "INVALID")
        self.send(packet("a", 1).ljust(1024))
        self.expect("ONLINE a 1 120")

    def test_one_alarm_per_outage_and_recovery(self):
        self.start(300)
        self.send(packet("a", 8))
        self.expect("ONLINE a 8 120")
        self.expect("OFFLINE a 8")
        self.send(packet("a", 8), "DUPLICATE")
        self.send(packet("a", 7), "STALE")
        with self.assertRaises(queue.Empty):
            self.events.get(timeout=0.5)
        self.send(packet("a", 9))
        self.expect("RECOVERED a 9 120")
        self.expect("OFFLINE a 9")

    def test_capacity_and_offline_eviction(self):
        self.start(1200)
        for i in range(64):
            self.send(packet(str(i), 1))
            self.expect(f"ONLINE {i} 1 120")
        self.send(packet("new", 1), "FULL")
        self.assertEqual({self.events.get(timeout=4) for _ in range(64)},
                         {f"OFFLINE {i} 1" for i in range(64)})
        self.send(packet("new", 1))
        self.expect("ONLINE new 1 120")

    def test_invalid_arguments(self):
        for args in ([], ["65536", "20"], ["0", "0"], ["0", "1x"]):
            result = subprocess.run([EXE, *args], stderr=subprocess.PIPE, timeout=5)
            self.assertEqual(result.returncode, 2)


if __name__ == "__main__":
    unittest.main()
