"""Background builder and MPC sender for the J-T Editor.

Whenever the baked programs of a plugin (J-10T, J-11T, J-12T) change, the editor rebuilds that plugin with the bundled
SDK tools (tools/build.py, then tools/package.py). "Send to MPC" installs the built zips with tools/mpc_remote.py
(update, restart, list) and nothing else. GPL-3.0-or-later.
"""
import glob, json, os, subprocess, sys, threading, time

import jt_data


def has_ziglang():
    try:
        import ziglang  # noqa: F401
        return True
    except Exception:
        return False


class Builder:
    def __init__(self, sdk_dir, state_path, get_data, eng_counts, plugins):
        self.sdk = sdk_dir
        self.state_path = state_path
        self.get_data = get_data          # pid -> deep copy of that plugin's library data (thread-safe)
        self.counts = eng_counts
        self.plugins = plugins
        self.cv = threading.Condition()
        self.due = {}                     # pid -> time at which to build
        self.status = {p: {"state": "idle", "hash": "", "zip": "", "time": 0, "log": "", "sent_hash": "", "sent_time": 0,
                           "patches": 0} for p in plugins}
        self.job = {"running": False, "ok": None, "log": "", "started": 0}
        self.current = None
        self._load()
        if not os.path.exists(os.path.join(self.sdk, "tools", "build.py")):
            for p in plugins:
                self.status[p].update(state="nosdk", log="The SDK bundle was not found next to the editor (sdk/ folder).")
        threading.Thread(target=self._loop, daemon=True).start()

    # ---- persistence ------------------------------------------------------------------------------------
    def _load(self):
        try:
            with open(self.state_path) as f: d = json.load(f)
            for p in self.plugins:
                s = d.get(p, {})
                self.status[p].update(hash=s.get("hash", ""), zip=s.get("zip", ""), time=s.get("time", 0),
                                      sent_hash=s.get("sent_hash", ""), sent_time=s.get("sent_time", 0))
                if self.status[p]["zip"] and not os.path.exists(self.status[p]["zip"]): self.status[p].update(zip="", hash="")
        except Exception:
            pass

    def _save(self):
        try:
            d = {p: {k: self.status[p][k] for k in ("hash", "zip", "time", "sent_hash", "sent_time")} for p in self.plugins}
            tmp = self.state_path + ".tmp"
            with open(tmp, "w") as f: json.dump(d, f, indent=1)
            os.replace(tmp, self.state_path)
        except Exception:
            pass

    # ---- scheduling -------------------------------------------------------------------------------------
    def touch(self, pid, delay=3.0):
        """The plugin's library changed: build it once things have been quiet for `delay` seconds."""
        if self.status[pid]["state"] == "nosdk": return
        with self.cv:
            self.due[pid] = time.time() + delay
            if self.status[pid]["state"] not in ("building",): self.status[pid]["state"] = "pending"
            self.cv.notify_all()

    def touch_all(self, delay=0.2):
        for p in self.plugins: self.touch(p, delay)

    def _loop(self):
        while True:
            with self.cv:
                now = time.time()
                ready = [p for p, t in self.due.items() if t <= now]
                if not ready:
                    wait = min([t - now for t in self.due.values()] or [3600.0])
                    self.cv.wait(timeout=max(0.05, min(wait, 3600.0)))
                    continue
                pid = ready[0]; del self.due[pid]
            try: self._build(pid)
            except Exception as ex:
                self.status[pid].update(state="error", log="Build crashed: %s" % ex)

    # ---- building ---------------------------------------------------------------------------------------
    def _run(self, cmd, log, timeout=1500):
        env = dict(os.environ); env["PYTHONDONTWRITEBYTECODE"] = "1"; env["PYTHONUNBUFFERED"] = "1"
        full = (["nice", "-n", "10"] if sys.platform != "win32" else []) + cmd
        p = subprocess.Popen(full, cwd=self.sdk, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        t0 = time.time()
        for line in p.stdout:
            log.append(line.rstrip("\n"))
            if time.time() - t0 > timeout: p.kill(); log.append("Timed out."); break
        return p.wait()

    def _build(self, pid):
        st = self.status[pid]
        data = self.get_data(pid)
        header = os.path.join(self.sdk, "plugins", pid, "src", "user_patches.h")
        _, h = jt_data.write_header(header, data, self.counts)
        n = sum(len(ps) for _, ps in jt_data.collect(data, self.counts))
        st["patches"] = n
        if st["hash"] == h and st["zip"] and os.path.exists(st["zip"]):
            st["state"] = "ok"; return
        st["state"] = "building"; log = []; self.current = pid
        self.status[pid]["log"] = ""
        py = sys.executable
        cmd = [py, os.path.join("tools", "build.py"), os.path.join("plugins", pid), "--target", "all"]
        if has_ziglang(): cmd += ["--zig", py]
        try:
            rc = self._run(cmd, log)
            if rc == 0:
                rc = self._run([py, os.path.join("tools", "package.py"), os.path.join("plugins", pid)], log)
            if rc != 0:
                st.update(state="error", log="\n".join(log[-40:])); return
            zips = sorted(glob.glob(os.path.join(self.sdk, "plugins", pid, "dist", "*-mpc.zip")), key=os.path.getmtime)
            if not zips:
                st.update(state="error", log="Build finished but no zip was found.\n" + "\n".join(log[-20:])); return
            st.update(state="ok", hash=h, zip=zips[-1], time=time.time(), log="")
            # edits that arrived during the build are picked up by the next due entry
            self._save()
        finally:
            self.current = None

    # ---- sending ----------------------------------------------------------------------------------------
    def view(self):
        out = {}
        for p in self.plugins:
            s = self.status[p]
            out[p] = {"state": s["state"], "time": s["time"], "log": s["log"], "patches": s["patches"], "built": bool(s["zip"]),
                      "sent_time": s["sent_time"], "unsent": bool(s["zip"]) and s["hash"] != s["sent_hash"]}
        return {"plugins": out, "job": dict(self.job), "building": self.current}

    def send(self, pids, address, drive):
        if self.job["running"]: return False, "A send is already running."
        for p in pids:
            s = self.status[p]
            if s["state"] in ("building", "pending") or not s["zip"]:
                return False, "%s is not built yet (status: %s). Wait for the build to finish." % (p, s["state"])
        zips = [self.status[p]["zip"] for p in pids]
        self.job = {"running": True, "ok": None, "log": "", "started": time.time()}
        threading.Thread(target=self._send, args=(list(pids), zips, address, str(drive)), daemon=True).start()
        return True, ""

    def _send(self, pids, zips, address, drive):
        log = []
        def push(line):
            log.append(line); self.job["log"] = "\n".join(log[-200:])
        py = sys.executable
        base = [py, os.path.join("tools", "mpc_remote.py"), "--address", address, "--drive", drive, "--yes", "--no-color"]
        ok = True
        try:
            # Only install (update), restart and list: nothing else is ever run against the MPC.
            for title, sub in (("Installing", ["update"] + zips), ("Restarting the MPC app", ["restart"]), ("Checking", ["list"])):
                push("== %s ==" % title)
                class L(list):
                    def append(self, x): push(x)
                rc = self._run(base + sub, L(), timeout=600)
                if rc != 0:
                    push("Stopped: the step above failed (exit code %d)." % rc); ok = False; break
            if ok:
                for p in pids:
                    self.status[p].update(sent_hash=self.status[p]["hash"], sent_time=time.time())
                self._save()
        except Exception as ex:
            push("Error: %s" % ex); ok = False
        self.job.update(running=False, ok=ok, log="\n".join(log[-200:]))
