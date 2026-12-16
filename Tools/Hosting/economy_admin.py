"""Private desktop monitor for the alpha operator. No administrative web listener."""
import argparse
from pathlib import Path
import collections
import datetime
import json
import queue
import threading
import time
import tkinter as tk
from tkinter import messagebox
from economy_link import Link, Listener, Local, client_config, context, enable_local

BG, PANEL, WHITE, MUTED = "#0b1421", "#152537", "#e3edf7", "#93aac1"
CYAN, GREEN, AMBER = "#69c8fa", "#78dfbf", "#ffbe67"


class Console:
    def __init__(self, window, host, connect=False, trace=None):
        self.want_link = connect
        self.trace = trace
        self.window = window
        window.title("Starshatter Wars   /   Economy administration")
        window.configure(bg=BG)
        window.geometry("880x610")
        window.minsize(810, 590)
        self.state, folder, self.world = client_config()
        self.link = Link(host, self.world, context(folder, False))
        self.server = None
        self.last = None
        self.revision = -1
        self.samples = collections.deque(maxlen=60)
        self.results = queue.Queue()
        self.busy = False
        self.online = False
        self.next = 0
        self.refreshing = True
        frame = tk.Frame(window, bg=BG)
        frame.pack(fill="both", expand=True, padx=25, pady=19)

        def label(parent, title, size=11, colour=WHITE, bg=BG):
            return tk.Label(parent, text=title, fg=colour, bg=bg, font=("Segoe UI", size), anchor="w")
        label(frame, "STARSHATTER WARS     /     PHASE 7                                      NL    •    EYGELSHOVEN", 10, CYAN).pack(fill="x")
        label(frame, "Economy operations", 22).pack(fill="x")
        label(frame, host + "    /    Mutual TLS    /    World " + self.world[:12], 10, MUTED).pack(fill="x")
        self.status = label(frame, "Connecting…", 13, AMBER)
        self.status.pack(fill="x", pady=8)
        grid = tk.Frame(frame, bg=BG)
        grid.pack(fill="x")
        self.cards = {}
        for i, name in enumerate(("World revision", "Inventories", "Active jobs", "Deliveries",
                                  "Last response", "Median response", "95th percentile", "Last good update")):
            grid.columnconfigure(i % 4, weight=1, uniform="cells")
            cell = tk.Frame(grid, bg=PANEL, padx=11, pady=6)
            cell.grid(row=i // 4, column=i % 4, sticky="ew", padx=3, pady=3)
            label(cell, name, 10, MUTED, PANEL).pack(fill="x")
            self.cards[name] = label(cell, "—", 15, WHITE, PANEL)
            self.cards[name].pack(fill="x")
        self.caption = label(frame, "Response time   /   last 60 checks", 10, MUTED)
        self.caption.pack(fill="x", pady=(10, 4))
        self.canvas = tk.Canvas(frame, height=74, bg=PANEL, highlightthickness=0)
        self.canvas.pack(fill="x")
        self.info = label(frame, "Waiting for a verified heartbeat", 10, MUTED)
        self.info.pack(fill="x", pady=6)
        buttons = tk.Frame(frame, bg=BG)
        buttons.pack(fill="x")
        for title, action in [("Refresh", self.refresh), ("Pause monitoring", self.pause),
                              ("Connect game", self.connect)]:
            button = tk.Button(buttons, text=title, command=action, bg="#254966", fg=WHITE,
                               relief="flat", padx=13, pady=5, font=("Segoe UI", 10))
            button.pack(side="left", padx=(0, 7))
            if title.startswith("Pause"):
                self.pause_button = button
            if title.startswith("Connect"):
                self.connect_button = button
        self.note = label(frame, "Monitoring only. Connect game before starting the launcher.", 10, CYAN)
        self.note.pack(fill="x", pady=7)
        window.protocol("WM_DELETE_WINDOW", self.close)
        window.after(100, self.tick)

    def refresh(self):
        self.next = 0
        if not self.busy:
            self.busy = True
            threading.Thread(target=self.fetch, daemon=True).start()

    def fetch(self):
        try:
            start = time.monotonic()
            code, raw = self.link.request("/status")
            data = json.loads(raw)
            if code != 200 or not data["online"] or abs(data["serverUtc"] - time.time()) > 10:
                raise ValueError("Stale status")
            self.results.put((data, round((time.monotonic()-start)*1000), ""))
        except Exception as exc:
            self.results.put((None, None, type(exc).__name__))

    def update(self, data, elapsed, error):
        self.online = False
        if data and data["revision"] >= self.revision:
            self.last = time.monotonic()
            self.revision = data["revision"]
            self.online = data["checkpointReady"] and data["npcAuthorityActive"]
            label = f"BUSY   /   Snapshot {data['snapshotAgeSeconds']:.1f}s old" if data.get("worldBusy") else "ONLINE   /   Checkpoint ready   /   NPC authority active"
            self.status.config(text=label if self.online
                               else "BLOCKED   /   Checkpoint or NPC authority unavailable",
                               fg=GREEN if self.online else AMBER)
            for title, key in zip(list(self.cards)[:4], ("revision","inventories","activeJobs","deliveredFreight")):
                self.cards[title].config(text=f"{data[key]:,}")
            utc = datetime.datetime.fromtimestamp(data["serverUtc"], datetime.timezone.utc)
            self.info.config(text=f"Server {utc:%H:%M:%S} UTC      •      Uptime {int(data['uptimeSeconds']):,} s      •      Economy clock {int(data['economySeconds']):,} s")
        else:
            elapsed = None
            self.status.config(text="STALE   /   " + (error or "Revision moved backwards") + "   /   Showing last verified data", fg=AMBER)
        self.samples.append(elapsed)
        times = sorted(t for t in self.samples if t is not None)
        self.cards["Last response"].config(text=f"{elapsed} ms" if elapsed is not None else "Failed")
        if times:
            for title, p in (("Median response", .5), ("95th percentile", .95)):
                self.cards[title].config(text=f"{times[int((len(times)*p)-1e-8)]} ms")
        self.caption.config(text=f"HTTPS response time    /    {len(times)} of {len(self.samples)} checks succeeded    /    Last 60 checks")
        self.canvas.delete("all")
        step = self.canvas.winfo_width()/60
        for i, value in enumerate(self.samples):
            height = max(3, 67*value/max(1,*times)) if value is not None else 67
            self.canvas.create_rectangle(i*step, 72-height, (i+1)*step-2, 72, fill=CYAN if value is not None else AMBER, outline="")

    def tick(self):
        if not self.results.empty():
            self.update(*self.results.get())
            self.busy = False
            self.next = time.monotonic()+5
            if self.want_link and self.online:
                self.want_link = False
                self.connect()
        if self.last:
            age = int(time.monotonic()-self.last)
            self.cards["Last good update"].config(text=f"{age} s ago")
            if age > 12:
                self.online = False
                self.status.config(text="STALE   /   Waiting for a fresh response", fg=AMBER)
        self.connect_button.config(state="normal" if self.online and not self.server else "disabled")
        if self.refreshing and not self.busy and self.next <= time.monotonic():
            self.refresh()
        self.window.after(250, self.tick)

    def pause(self):
        self.refreshing = not self.refreshing
        self.pause_button.config(text="Pause monitoring" if self.refreshing else "Resume monitoring")

    def connect(self):
        if self.server or not self.online:
            return
        try:
            server = Listener(("127.0.0.1",18981), Local)
            server.tls, server.host, server.link = None, "127.0.0.1:18981", self.link
            enable_local(server, self.state, self.trace)
            threading.Thread(target=server.serve_forever, daemon=True).start()
            self.server = server
            self.note.config(text="Game link active. Leave this window open while playing.")
        except OSError as exc:
            self.note.config(text="Cannot start link. Check port 18981 and local file access. " + type(exc).__name__, fg=AMBER)

    def close(self):
        if self.server:
            if not messagebox.askyesno("Disconnect game?", "Closing will disconnect this laptop. The VPS will keep running. Continue?"):
                return
            self.server.shutdown()
            self.server.server_close()
        self.window.destroy()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", required=True)
    parser.add_argument("--smoke", action="store_true")
    parser.add_argument("--connect", action="store_true")
    parser.add_argument("--trace", type=Path)
    parser.add_argument("--seconds", type=int, default=21)
    args = parser.parse_args()
    root = tk.Tk()
    app = Console(root, args.host, args.connect, args.trace)
    if args.smoke:
        root.after(args.seconds*1000, root.destroy)
    root.mainloop()
    if args.smoke:
        print("Verified responses", sum(x is not None for x in app.samples), "revision", app.revision)
        raise SystemExit(0 if app.last else 1)
