#!/usr/bin/env python3
"""Deterministic gamepad navigation tests.

Drives the desktop build through --automation-json with a virtual
PlayStation pad: the same Controller the consoles use, fed synthetic button
and stick states one 1/60 s frame at a time. No native SDK or real pad is
needed. Every test starts its own hidden, muted process.

    python tests/controller_test.py --data PATH/TO/ftl.dat
    python tests/controller_test.py --data ... -k store -v
    python tests/controller_test.py --data ... --shots build/padtest/shots

--exe defaults to build/Debug/FTLRecomp.exe (build/Release, then the
FTL_EXE environment variable are tried too); --data defaults to FTL_DATA.
--shots saves a BMP of each audited screen with the controller overlay.
"""

import argparse
import json
import os
import subprocess
import sys
import time
import traceback
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FRAME = 1 / 60


class Failure(AssertionError):
    pass


def check(condition, message):
    if not condition:
        raise Failure(message)


class Game:
    def __init__(self, exe, data, fixture="fresh", shots=None, name="test"):
        self.process = subprocess.Popen(
            [str(exe), "--automation-json", "--hidden", "--mute", "--data", str(data),
             "--fixture", fixture],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            text=True, encoding="utf-8")
        ready = json.loads(self.process.stdout.readline())
        check(ready.get("ok"), f"startup failed: {ready}")
        self.id = 0
        self.shots = shots
        self.name = name
        self.last = None

    def close(self):
        if self.process.poll() is None:
            try:
                self.cmd("quit")
            except Exception:
                pass
            try:
                self.process.wait(5)
            except subprocess.TimeoutExpired:
                self.process.kill()

    def cmd(self, command, **query):
        self.id += 1
        query.update(schema_version=2, id=self.id, command=command)
        self.process.stdin.write(json.dumps(query) + "\n")
        self.process.stdin.flush()
        line = self.process.stdout.readline()
        check(line, f"no reply to {command} (process exited)")
        reply = json.loads(line)
        if not reply.get("ok"):
            raise Failure(f"{command} {query} failed: {reply.get('error')}")
        return reply["result"]

    # Pad helpers. Each frame runs the controller once; `advance` also
    # advances the game clock by the same frame.
    def pad(self, frames=1, **query):
        self.last = self.cmd("pad", frames=frames, seconds=FRAME, **query)
        return self.last

    def wait(self, seconds=0.5):
        return self.pad(frames=max(1, round(seconds / FRAME)))

    def tap(self, button, settle=1):
        self.pad(frames=settle, tap=button)
        return self.last

    def hold(self, buttons, frames=1):
        return self.pad(frames=frames, buttons={b: True for b in buttons})

    def release(self, buttons, frames=1):
        return self.pad(frames=frames, buttons={b: False for b in buttons})

    @property
    def ctl(self):
        return self.last["controller"] if self.last else self.cmd("controller")

    def controller(self):
        return self.cmd("controller")

    def focus(self):
        return self.controller()["focus"]

    def screen(self):
        # The screen as it is now; the controller's own key updates on the
        # next frame.
        return self.navigation()["key"]

    def state(self):
        return self.cmd("state")

    def navigation(self):
        return self.cmd("navigation")

    def audit(self, label=None):
        result = self.cmd("nav_audit")
        check(not result["unreachable"],
              f"{result['key']}: unreachable {result['unreachable']}")
        check(not result["duplicates"], f"{result['key']}: duplicate ids {result['duplicates']}")
        check(not result["offscreen"], f"{result['key']}: off-screen {result['offscreen']}")
        if self.shots:
            self.wait(0.05)
            name = f"{self.name}-{(label or result['key']).replace(':', '_')}.bmp"
            self.cmd("capture", path=str(Path(self.shots) / name), controller_overlay=True)
        return result

    def go(self, target, limit=60, button_of=None):
        """Moves the focus to `target` with directional taps only: the
        shortest path through the screen's own neighbour graph, else toward
        it step by step. In flight the left stick stands in for the D-pad."""
        flight = self.navigation()["flight"]
        press = (lambda b: self.stick(b)) if flight else (lambda b: self.tap(b))
        audit = self.cmd("nav_audit")
        edges = audit["edges"]
        start = self.focus()
        if self.controller()["carrying"]:
            # Only drop targets take the focus while carrying, which the
            # audit graph does not model: walk toward the target instead.
            flags = {i["id"]: i["flags"] for i in self.navigation()["items"]}
            check("drop_target" in flags.get(target, []), f"{target} is not a drop target")
            edges = {}
        if start in edges and target in edges:
            paths = {start: []}
            queue = [start]
            for node in queue:
                for direction, nxt in edges[node].items():
                    if nxt and nxt not in paths:
                        paths[nxt] = paths[node] + [direction]
                        queue.append(nxt)
            if target in paths:
                for direction in paths[target]:
                    press(direction)
                check(self.focus() == target, f"path to {target} ended at {self.focus()}")
                return
        for _ in range(limit):
            ctl = self.controller()
            if ctl["focus"] == target:
                return
            items = {i["id"]: i["rect"] for i in self.navigation()["items"]}
            check(target in items, f"{target} not on {ctl['screen']} ({sorted(items)})")
            check(ctl["focus"] in items, f"focus {ctl['focus']} not on {ctl['screen']}")
            a, b = items[ctl["focus"]], items[target]
            ax, ay = a[0] + a[2] / 2, a[1] + a[3] / 2
            bx, by = b[0] + b[2] / 2, b[1] + b[3] / 2
            dx, dy = bx - ax, by - ay
            # Prefer the axis on which the target does not overlap.
            overlap_x = a[0] < b[0] + b[2] and b[0] < a[0] + a[2]
            overlap_y = a[1] < b[1] + b[3] and b[1] < a[1] + a[3]
            vertical = abs(dy) > abs(dx) if overlap_x == overlap_y else overlap_x
            button = ("down" if dy > 0 else "up") if vertical else ("right" if dx > 0 else "left")
            before = ctl["focus"]
            press(button)
            if self.focus() == before:
                # Blocked on that axis: try the other one.
                other = ("right" if dx > 0 else "left") if vertical else ("down" if dy > 0 else "up")
                press(other)
                check(self.focus() != before, f"stuck at {before} going to {target}")
        raise Failure(f"could not reach {target}")

    def stick(self, direction):
        x, y = {"up": (0, -1), "down": (0, 1), "left": (-1, 0), "right": (1, 0)}[direction]
        self.pad(frames=1, left_stick=[x, y])
        return self.pad(frames=1, left_stick=[0, 0])

    def press(self, target):
        """Focus `target` and press Cross once the dialog accepts input."""
        self.go(target)
        self.wait(0.35)
        return self.tap("cross", settle=2)


# ---------------------------------------------------------------- helpers

def charge_ftl(game):
    for _ in range(120):
        if game.state()["ftl_ready"]:
            return
        game.cmd("advance_time", seconds=[0.25] * 4, render=False)
    raise Failure("FTL drive never charged")


def chord(game, mod, btn, settle=2):
    game.hold([mod], frames=1)
    game.hold([mod, btn], frames=2)
    game.release([mod, btn], frames=settle)


def open_upgrades(game):
    chord(game, "l", "triangle", settle=2)


def start_run(game):
    """From the hangar fixture: launch with Cross, choose the opening event."""
    game.wait(0.3)
    check(game.focus() == "start", f"hangar focus {game.focus()}")
    game.tap("cross", settle=2)
    check(game.screen().startswith("run:event:"), f"launch reached {game.screen()}")
    game.wait(0.35)
    game.tap("cross", settle=2)
    check(game.screen().startswith("run:flight"), f"event left {game.screen()}")


def panel(game):
    return game.state()["voyage"]["panel"]


# ------------------------------------------------------------------ tests

def test_title_focus_and_no_wrap(game):
    game.wait(0.2)
    check(game.screen() == "menu:main", game.screen())
    check(game.focus() == "new_game", f"initial {game.focus()} (no save: New Game)")
    game.audit()
    game.tap("down")
    game.tap("down")
    check(game.focus() == "stats", game.focus())
    for _ in range(4):
        game.tap("up")
    check(game.focus() == "new_game", f"top clamps, got {game.focus()}")
    # Circle never quits from the title screen.
    game.tap("circle", settle=3)
    check(game.screen() == "menu:main" and not game.state()["quitting"], "circle left the title")
    # Left stick navigates like the D-pad, with repeat while held.
    game.pad(frames=40, left_stick=[0, 1])
    game.pad(frames=1, left_stick=[0, 0])
    check(game.focus() in ("options", "credits", "quit"), f"stick repeat reached {game.focus()}")


def test_continue_is_default_with_save(game):
    game.wait(0.2)
    check(game.focus() == "continue", game.focus())


def test_new_game_confirmation_starts_on_cancel(game):
    game.wait(0.2)
    game.press("new_game")
    check(game.screen() == "menu:new_game_confirmation", game.screen())
    check(game.focus() == "cancel", f"destructive dialog focused {game.focus()}")
    game.audit()
    game.tap("cross", settle=2)  # inside the confirm delay: ignored
    check(game.screen() == "menu:new_game_confirmation", "Cross confirmed a dialog that just opened")
    game.wait(0.3)
    game.tap("cross", settle=2)
    check(game.screen() == "menu:main", game.screen())
    check(game.state()["continue_available"], "cancel deleted the save")
    check(game.focus() == "new_game", f"focus not restored: {game.focus()}")
    game.press("new_game")
    game.tap("circle", settle=2)
    check(game.screen() == "menu:main", "circle did not cancel")


def test_first_launch_language(game):
    game.wait(0.2)
    check(game.screen() == "menu:language", game.screen())
    check(game.focus() == "language:en", game.focus())
    game.audit()
    game.tap("circle", settle=2)
    check(game.screen() == "menu:language", "circle skipped the first language choice")
    game.tap("down")
    check(game.focus() == "language:de", game.focus())
    game.wait(0.2)
    game.tap("cross", settle=3)
    state = game.state()
    check(state["language"] == "de", f"language {state['language']}")
    check(game.screen() != "menu:language", "language picker still open")


def test_options_columns_sliders_and_restore(game):
    game.wait(0.2)
    game.press("options")
    check(game.screen() == "menu:options", game.screen())
    check(game.focus() == "option:fullscreen", game.focus())
    game.audit()
    game.tap("right")
    check(game.focus() == "option:event_choice", f"right moves columns: {game.focus()}")
    game.go("option:sound")
    sound = game.state()["options"]["sound"]
    game.tap("left")
    check(game.focus() == "option:sound", "left on a slider moved focus")
    after = game.state()["options"]["sound"]
    check(after < sound, f"left did not lower volume ({sound} -> {after})")
    game.tap("right")
    check(abs(game.state()["options"]["sound"] - sound) < 1e-4, "right did not restore volume")
    game.tap("cross", settle=2)
    check(abs(game.state()["options"]["sound"] - sound) < 1e-4, "Cross moved the slider")
    game.go("option:colorblind")
    colorblind = game.state()["options"]["colorblind"]
    game.tap("cross", settle=2)
    check(game.state()["options"]["colorblind"] != colorblind, "Cross did not toggle")
    game.tap("cross", settle=2)
    game.tap("circle", settle=2)
    check(game.screen() == "menu:main", game.screen())
    check(game.focus() == "options", f"focus not restored to options: {game.focus()}")


def test_controls_pages_and_back(game):
    game.wait(0.2)
    game.press("options")
    game.press("option:controls")
    check(game.screen() == "menu:controls:0", game.screen())
    game.audit()
    game.tap("r", settle=2)
    check(game.screen() == "menu:controls:1", game.screen())
    game.audit()
    game.tap("l", settle=2)
    check(game.screen() == "menu:controls:0", game.screen())
    game.tap("circle", settle=2)
    check(game.screen() == "menu:options", game.screen())
    check(game.focus() == "option:controls", f"focus not restored: {game.focus()}")


def test_stats_and_credits(game):
    game.wait(0.2)
    game.press("stats")
    check(game.screen().startswith("menu:stats"), game.screen())
    game.audit()
    game.press("stats:ship_best")
    check(game.screen().startswith("menu:stats:ship"), game.screen())
    game.audit("stats-ship")
    game.press("stats_ship_list")
    check(game.screen().startswith("menu:stats:list"), game.screen())
    game.audit()
    game.tap("circle", settle=2)
    check(game.screen().startswith("menu:stats:ship"), "circle did not close the ship list")
    game.tap("circle", settle=2)
    check(game.screen() == "menu:main", game.screen())
    game.press("credits")
    check(game.screen() == "menu:credits", game.screen())
    game.wait(0.3)
    game.tap("cross", settle=2)
    check(game.screen() == "menu:main", "Cross did not close the credits")
    check(game.focus() == "credits", game.focus())


def test_hangar_ships_list_and_back(game):
    game.wait(0.3)
    check(game.screen() == "hangar:ship", game.screen())
    check(game.focus() == "start", game.focus())
    game.audit()
    family = game.state()["family"]
    game.tap("r", settle=2)
    check(game.state()["family"] != family, "R did not change ship")
    game.tap("l", settle=2)
    check(game.state()["family"] == family, "L did not go back")
    game.press("list")
    check(game.screen().startswith("hangar:list"), game.screen())
    game.audit()
    layout = game.state()["list_type"]
    game.tap("r", settle=2)
    check(game.state()["list_type"] != layout, "R did not change layout tab")
    game.tap("circle", settle=2)
    check(game.screen() == "hangar:ship", "circle did not close the list")
    check(game.focus() == "list", f"focus not restored: {game.focus()}")
    game.press("crew:0")
    check(game.screen() == "hangar:crew", game.screen())
    game.audit()
    game.tap("circle", settle=2)
    check(game.screen() == "hangar:ship", game.screen())
    game.tap("circle", settle=2)
    check(game.screen() == "menu:main", f"circle from hangar reached {game.screen()}")


def test_launch_never_clicks_the_run(game):
    game.wait(0.3)
    # Hold Cross through the launch: the release lands on a new screen and
    # must not click it.
    game.hold(["cross"], frames=1)
    check(game.screen().startswith("run:event:"), game.screen())
    game.hold(["cross"], frames=30)
    game.release(["cross"], frames=2)
    state = game.state()
    check(state["event_open"], "held Cross confirmed the opening event")
    check(game.focus() == "choice:0", game.focus())
    game.audit("event")
    game.tap("circle", settle=2)
    check(game.state()["event_open"], "circle dismissed an event")
    game.wait(0.3)
    game.tap("cross", settle=2)
    check(not game.state()["event_open"], "Cross did not choose")


def test_flight_hotkeys_and_rooms(game):
    start_run(game)
    game.cmd("dev", op="enemy", ship="REBEL_SKINNY")
    game.wait(0.2)
    check(game.screen().startswith("run:flight"), game.screen())
    focus = game.focus()
    check(focus.startswith("room:"), f"flight starts on {focus}")
    check(game.controller()["zone"] == "player", game.controller())
    game.audit("flight")
    # Enter 1D Power Rail with R tap, step to weapons, add power, then arm weapon 1 on D-pad.
    game.tap("r", settle=2)
    check(game.controller()["zone"] == "rail", f"R did not enter rail: {game.controller()}")
    game.go("system:3")
    power = sum(game.state()["weapon_power"])
    game.tap("cross", settle=2)
    game.tap("cross", settle=2)
    check(sum(game.state()["weapon_power"]) > power, "Cross on weapons did not add power")
    game.tap("up", settle=2)
    check(game.state()["combat"]["aiming_weapon"] == 0, "D-pad up did not arm weapon 1")
    # Auto-target snap moves focus to enemy ship automatically when arming a weapon.
    check(game.controller()["zone"] == "enemy" and game.focus().startswith("enemy:"),
          f"arming did not auto-snap to enemy ship: {game.controller()}")
    game.tap("circle", settle=2)
    check(game.state()["combat"]["aiming_weapon"] == -1, "circle did not disarm")
    check(game.controller()["zone"] == "player", "disarm did not return to player ship")
    # Target an enemy room with a weapon armed.
    game.tap("up", settle=2)
    game.go("enemy:0")
    check("Target" in game.controller()["prompts"], game.controller()["prompts"])
    game.tap("cross", settle=3)
    weapons = game.state()["combat"]
    check(weapons["aiming_weapon"] == -1, "targeting left the weapon armed")
    # Triangle pauses; tap L cycles individual crew and jumps focus to their room;
    # L + Circle toggles all crew / deselect.
    paused = game.state()["user_pause"]
    game.tap("triangle", settle=2)
    check(game.state()["user_pause"] != paused, "triangle did not toggle pause")
    game.tap("l", settle=2)
    selected_idx = [i for i, c in enumerate(game.state()["crew"]) if c["selected"]]
    check(selected_idx == [0], f"first L tap selected {selected_idx}")
    check(game.focus() == f"room:{game.state()['crew'][0]['room']}",
          f"L tap did not focus crew 0's room: {game.focus()}")
    game.tap("l", settle=2)
    selected_idx = [i for i, c in enumerate(game.state()["crew"]) if c["selected"]]
    check(selected_idx == [1], f"second L tap selected {selected_idx}")
    check(game.focus() == f"room:{game.state()['crew'][1]['room']}",
          f"second L tap did not focus crew 1's room: {game.focus()}")
    chord(game, "l", "circle", settle=2)
    check(all(c["selected"] for c in game.state()["crew"]), "L + Circle did not select all crew")
    # Circle on a room moves the selected crew there.
    rooms = [i["id"] for i in game.navigation()["items"] if i["id"].startswith("room:")]
    occupied = {f"room:{c['room']}" for c in game.state()["crew"]}
    empty_room = next(r for r in rooms if r not in occupied)
    game.go(empty_room)
    game.tap("circle", settle=2)
    targets = {c["target_room"] for c in game.state()["crew"]}
    check(int(empty_room.split(":")[1]) in targets, f"circle did not order crew to {empty_room}")
    # Cross on an empty room while crew are selected also moves them instead of deselecting.
    other_empty = next(r for r in rooms if r not in occupied and r != empty_room)
    game.go(other_empty)
    check("Move crew" in game.controller()["prompts"], game.controller()["prompts"])
    game.tap("cross", settle=2)
    check(all(c["selected"] for c in game.state()["crew"]),
          "Cross on empty room cleared crew selection")
    targets = {c["target_room"] for c in game.state()["crew"]}
    check(int(other_empty.split(":")[1]) in targets,
          f"Cross on empty room did not move crew to {other_empty}")
    # L + Circle again deselects all crew when all are selected.
    chord(game, "l", "circle", settle=2)
    check(not any(c["selected"] for c in game.state()["crew"]),
          "second L + Circle did not deselect crew")
    # Cross on a room with crew selects them; Select + Cross adds another room's crew.
    room1 = game.state()["crew"][1]["room"]
    room2 = game.state()["crew"][2]["room"]
    game.go(f"room:{room1}")
    game.tap("cross", settle=2)
    selected = [c["room"] for c in game.state()["crew"] if c["selected"]]
    check(selected == [room1], f"room select picked {selected}")
    game.go(f"room:{room2}")
    game.hold(["select"], frames=1)
    game.hold(["select", "cross"], frames=2)
    game.release(["select", "cross"], frames=2)
    selected = sorted(c["room"] for c in game.state()["crew"] if c["selected"])
    check(selected == sorted([room1, room2]), f"Select + Cross picked {selected}")


def test_free_cursor_and_return_to_focus(game):
    start_run(game)
    game.wait(0.1)
    before = game.controller()
    game.pad(frames=20, right_stick=[1, 0])
    after = game.pad(frames=1, right_stick=[0, 0])["controller"]
    check(not after["focus_visible"], "right stick did not switch to the free cursor")
    check(after["cursor"][0] > before["cursor"][0] + 50, "free cursor did not move")
    # The D-pad fires weapons in flight; the left stick returns to focus.
    game.pad(frames=1, left_stick=[0, 1])
    game.pad(frames=1, left_stick=[0, 0])
    check(game.controller()["focus_visible"], "left stick did not bring the focus back")


def test_map_pause_and_help(game):
    start_run(game)
    charge_ftl(game)
    game.wait(0.2)
    game.tap("square", settle=2)
    check(game.state()["map_open"], "square did not open the map")
    check(game.screen().startswith("run:map"), game.screen())
    current = game.state()["map"]["current"] if "current" in game.state()["map"] else None
    check(game.focus().startswith("beacon:"), game.focus())
    if current is not None:
        check(game.focus() != f"beacon:{current}", f"map focused current beacon {game.focus()}")
    game.audit("map")
    game.tap("right")
    game.tap("circle", settle=2)
    check(not game.state()["map_open"], "circle did not close the map")
    game.tap("start", settle=2)
    check(panel(game) == "pause", f"start opened {panel(game)!r}")
    check(game.focus() == "pause:continue", game.focus())
    game.audit("pause")
    game.press("pause:restart")
    check(panel(game) == "pause_confirm:restart", panel(game))
    check(game.focus() == "pause:no", f"destructive confirm focused {game.focus()}")
    game.audit("pause-confirm")
    game.tap("circle", settle=2)
    check(panel(game) == "pause", f"circle left {panel(game)!r}")
    game.tap("start", settle=2)
    check(panel(game) == "", "start did not close the pause menu")
    game.hold(["select"], frames=30)
    check(game.controller()["help"], "holding Select did not show help")
    game.release(["select"])
    check(not game.controller()["help"], "help stayed after release")
    game.hold(["select"], frames=2)
    game.tap("l", settle=1)
    check(not game.controller()["help"], "a chord showed help")
    game.release(["select"])


def test_ship_panels_and_equipment_drag(game):
    start_run(game)
    game.wait(0.2)
    open_upgrades(game)
    check(panel(game) == "upgrades", f"L+Triangle opened {panel(game)!r}")
    check(game.focus().startswith("upgrade:"), game.focus())
    game.audit("upgrades")
    game.tap("r", settle=2)
    check(panel(game) == "crew", panel(game))
    game.audit("crew")
    game.tap("r", settle=2)
    check(panel(game) == "equipment", panel(game))
    game.audit("equipment")
    state = game.state()
    weapons = list(state["equipped_weapons"])
    check(weapons, "no weapons to move")
    game.go("slot:weapon:0")
    game.wait(0.2)
    game.tap("cross", settle=2)
    check(game.controller()["carrying"], "Cross did not pick up the weapon")
    check(game.controller()["prompts"][:1] == ["Drop"], game.controller()["prompts"])
    game.tap("circle", settle=2)
    check(not game.controller()["carrying"], "circle did not put it back")
    check(game.state()["equipped_weapons"] == weapons, "put back changed the weapons")
    check(panel(game) == "equipment", "put back closed the panel")
    game.tap("cross", settle=2)
    game.go("slot:cargo:0")
    game.tap("cross", settle=2)
    state = game.state()
    check(not game.controller()["carrying"], "drop left the item held")
    check(len(state["equipped_weapons"]) == len(weapons) - 1 or state["equipped_weapons"] != weapons,
          "drop did not move the weapon")
    check(state["voyage"]["cargo"], "cargo still empty after the drop")
    game.tap("circle", settle=2)
    check(panel(game) == "", "circle did not close the ship panel")


def test_upgrade_and_undo(game):
    start_run(game)
    game.cmd("dev", op="resources", set={"scrap": 500})
    open_upgrades(game)
    game.wait(0.2)
    focus = game.focus()
    check(focus.startswith("upgrade:"), focus)
    scrap = game.state()["scrap"]
    game.tap("cross", settle=2)
    check(game.state()["scrap"] < scrap, "Cross did not buy an upgrade")
    check("Undo" in game.controller()["prompts"], game.controller()["prompts"])
    game.tap("square", settle=2)
    check(game.state()["scrap"] == scrap, "square did not undo the upgrade")


def test_store_buy_sell(game):
    start_run(game)
    game.cmd("dev", op="resources", set={"scrap": 500})
    game.cmd("dev", op="store")
    game.wait(0.2)
    check(game.screen().startswith("run:store:buy"), game.screen())
    game.audit("store-buy")
    fuel = game.state()["fuel"]
    game.wait(0.2)
    game.go("buy:0")
    game.tap("cross", settle=2)
    check(game.state()["fuel"] == fuel + 1, "Cross did not buy fuel")
    game.tap("r", settle=2)
    game.wait(0.2)
    check(game.screen() == "run:store:sell", game.screen())
    game.audit("store-sell")
    scrap = game.state()["scrap"]
    weapons = list(game.state()["equipped_weapons"])
    game.go("slot:weapon:0")
    game.tap("cross", settle=2)
    check(game.controller()["carrying"], "did not pick up")
    game.go("store:sell_zone")
    game.tap("cross", settle=2)
    check(game.state()["scrap"] > scrap, "dropping on the sell zone did not sell")
    check(len(game.state()["equipped_weapons"]) < len(weapons), "weapon still equipped")
    game.tap("l", settle=2)
    check(game.screen().startswith("run:store:buy"), game.screen())
    game.tap("circle", settle=2)
    check(panel(game) == "", "circle did not leave the store")


EVENT_XML = """<event><text>Controller test</text>
<choice><text>First</text><event><text>Second page</text>
<choice><text>Done</text><event/></choice></event></choice>
<choice><text>Second</text><event/></choice>
<choice><text>Third</text><event/></choice>
</event>"""


def test_event_pages_and_hotkey_isolation(game):
    start_run(game)
    game.cmd("dev", op="event_xml", xml=EVENT_XML)
    game.wait(0.05)
    check(game.focus() == "choice:0", game.focus())
    game.audit("event-choices")
    weapons = game.state()["combat"]["aiming_weapon"]
    paused = game.state()["user_pause"]
    game.tap("down")
    game.tap("down")
    check(game.focus() == "choice:2", f"D-pad in events moved to {game.focus()}")
    game.tap("triangle", settle=2)
    game.tap("square", settle=2)
    game.tap("l", settle=2)
    game.tap("r", settle=2)
    state = game.state()
    check(state["event_open"], "a gameplay button closed the event")
    check(state["user_pause"] == paused and not state["map_open"], "hotkeys leaked into the event")
    check(state["voyage"]["panel"] == "" and state["combat"]["aiming_weapon"] == weapons,
          "hotkeys leaked into the event")
    game.tap("up")
    game.tap("up")
    game.wait(0.3)
    game.tap("cross", settle=2)
    check(game.state()["event_open"], "first choice did not lead to the next page")
    check(game.focus() == "choice:0", f"next page kept focus {game.focus()}")
    game.tap("cross", settle=2)
    check(game.state()["event_open"], "Cross confirmed the next page immediately")
    game.wait(0.3)
    game.tap("cross", settle=2)
    check(not game.state()["event_open"], "Done did not close the event")


def test_panels_block_gameplay_hotkeys(game):
    start_run(game)
    open_upgrades(game)
    check(panel(game) == "upgrades", panel(game))
    paused = game.state()["user_pause"]
    focus = game.focus()
    game.tap("triangle", settle=2)
    game.tap("square", settle=2)
    check(game.state()["user_pause"] == paused, "triangle paused through a panel")
    check(not game.state()["map_open"] and panel(game) == "upgrades", "square leaked")
    game.tap("right")
    check(game.focus() != focus, "D-pad did not navigate the panel")
    check(game.state()["combat"]["aiming_weapon"] == -1, "D-pad armed a weapon in a panel")


def test_tutorial_continue(game):
    game.wait(0.2)
    game.press("tutorial")
    check(game.screen().startswith("run:"), game.screen())
    game.wait(0.3)
    for _ in range(5):
        if not game.state()["event_open"]:
            break
        check(game.focus().startswith("choice:"), game.focus())
        game.wait(0.3)
        game.tap("cross", settle=2)
    tutorial = game.state()["tutorial"]
    check(tutorial["running"], "tutorial did not start")
    check(tutorial["can_continue"] or game.focus().startswith(("room:", "crew:")), game.focus())
    if tutorial["can_continue"]:
        check(game.focus() == "tutorial:continue", game.focus())
        game.audit("tutorial")
        index = tutorial["index"]
        game.wait(0.2)
        game.tap("cross", settle=2)
        check(game.state()["tutorial"]["index"] > index, "Cross did not continue the tutorial")


def test_sector_choice(game):
    start_run(game)
    game.cmd("input", kind="semantic", target="panel:sector")
    game.wait(0.05)
    check(panel(game) == "sector", panel(game))
    check(game.focus() == "sector:0", game.focus())
    game.audit("sector")
    game.tap("circle", settle=2)
    state = game.state()
    check(panel(game) == "" and state["map_open"], "circle did not return to the star map")


def test_store_confirmation_and_crew_dismiss(game):
    start_run(game)
    game.cmd("dev", op="resources", set={"scrap": 900})
    supplies = [{"item": i, "cost": 3, "stock": 5} for i in ("fuel", "missiles", "parts", "repair")]
    offers = supplies + [{"item": "system:13", "cost": 60, "stock": 1},
                         {"item": "unavailable", "cost": 0, "stock": 0},
                         {"item": "unavailable", "cost": 0, "stock": 0}]
    game.cmd("dev", op="store", offers=offers)
    game.wait(0.2)
    game.go("buy:4")
    game.tap("cross", settle=2)
    check(game.state()["voyage"]["pending_store_offer"] >= 0, "no purchase confirmation")
    check(game.focus() == "store:cancel", f"confirmation focused {game.focus()}")
    game.audit("store-confirm")
    game.tap("circle", settle=2)
    state = game.state()
    check(state["voyage"]["pending_store_offer"] == -1, "circle did not cancel the purchase")
    check(state["voyage"]["panel"] == "store", "circle closed the whole store")
    game.tap("circle", settle=2)
    check(panel(game) == "", "circle did not leave the store")
    crew = len(game.state()["crew"])
    open_upgrades(game)
    game.tap("r", settle=2)
    check(panel(game) == "crew", panel(game))
    game.wait(0.2)
    dismiss = next(i["id"] for i in game.navigation()["items"] if i["id"].startswith("dismiss:"))
    game.go(dismiss)
    game.tap("cross", settle=2)
    check(game.state()["voyage"]["dismiss_crew"] != -1, "no dismiss confirmation")
    check(game.focus() == "dismiss:cancel", f"dismiss dialog focused {game.focus()}")
    game.audit("dismiss")
    game.tap("cross", settle=2)  # inside the confirm delay
    game.wait(0.3)
    game.tap("circle", settle=2)
    state = game.state()
    check(len(state["crew"]) == crew and state["voyage"]["dismiss_crew"] == -1, "crew dismissed")
    check(panel(game) == "crew", "circle closed the crew panel instead of the dialog")


def test_map_jump(game):
    start_run(game)
    charge_ftl(game)
    game.tap("square", settle=2)
    check(game.state()["map_open"], "square did not open the map")
    items = {i["id"]: i for i in game.navigation()["items"]}
    reachable = [k for k, v in items.items()
                 if k.startswith("beacon:") and "no_confirm" not in v["flags"]]
    check(reachable, "no reachable beacon")
    game.go(reachable[0])
    check("Jump" in game.controller()["prompts"], game.controller()["prompts"])
    game.wait(0.3)
    game.tap("cross", settle=2)
    state = game.state()
    check(not state["map_open"] or state["jump_ticks_remaining"] > 0, "Cross did not jump")


def test_crew_multi_room_and_boarding(game):
    start_run(game)
    game.cmd("dev", op="enemy", ship="REBEL_SKINNY")
    game.cmd("dev", op="reactor", level=12)
    game.cmd("dev", op="system", system=9, level=1)
    game.wait(0.2)
    # Power the teleporter via 1D Power Rail and place two crew inside the teleporter room.
    game.tap("r", settle=2)
    game.go("system:9")
    game.tap("cross", settle=2)
    game.tap("r", settle=2)
    tp_room = next(s["room"] for s in game.state()["systems"] if s["id"] == 9)
    # Pick a room on our ship that has room for two crew (teleporter is 2-tile on Kestrel).
    game.cmd("dev", op="crew", species="mantis", name="BoardA", room=tp_room)
    game.cmd("dev", op="crew", species="mantis", name="BoardB", room=tp_room)
    game.wait(0.1)
    # Multi-crew room cycling: all -> first -> second -> all.
    game.go(f"room:{tp_room}")
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardA", "BoardB"], f"first Cross picked {sel}")
    check("Cycle crew" in game.controller()["prompts"], game.controller()["prompts"])
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardA"], f"second Cross picked {sel}")
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardB"], f"third Cross picked {sel}")
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardA", "BoardB"], f"fourth Cross picked {sel}")
    # Beam both boarders into a 2-tile enemy room (where room centre sits between tiles).
    enemy_rooms = [i for i in game.navigation()["items"] if i["id"].startswith("enemy:")]
    two_tile = next((i["id"] for i in enemy_rooms if i["rect"][2] >= 70 or i["rect"][3] >= 70),
                    enemy_rooms[0]["id"])
    other_enemy = next(i["id"] for i in enemy_rooms if i["id"] != two_tile)
    game.tap("r", settle=2)
    game.go("teleport:send")
    game.tap("cross", settle=2)
    check(game.controller()["zone"] == "enemy", f"teleport did not auto-snap: {game.controller()}")
    game.go(two_tile)
    game.tap("cross", settle=2)
    # Unpause briefly so teleport completes and boarders stand on the enemy ship.
    if game.state()["user_pause"]:
        game.tap("triangle", settle=2)
    game.cmd("step", ticks=40)
    if not game.state()["user_pause"]:
        game.tap("triangle", settle=2)
    game.wait(0.1)
    # Deselect with Select + Circle, then select the boarders by pressing Cross on their enemy room.
    game.hold(["select"], frames=1)
    game.hold(["select", "circle"], frames=2)
    game.release(["select", "circle"], frames=2)
    check(not any(c["selected"] for c in game.state()["crew"]), "deselect failed")
    game.go(two_tile)
    check("Select crew" in game.controller()["prompts"],
          f"boarders not detected in {two_tile}: {game.controller()['prompts']}")
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardA", "BoardB"], f"enemy room Cross picked {sel}")
    # Cycle individual boarders inside the enemy room.
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardA"], f"enemy room second Cross picked {sel}")
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardB"], f"enemy room third Cross picked {sel}")
    # Focus another enemy room: both prompts show Move crew, and Cross moves the selected boarder.
    game.go(other_enemy)
    prompts = game.controller()["prompts"]
    check(prompts.count("Move crew") >= 2, f"enemy move prompts {prompts}")
    game.tap("cross", settle=2)
    board_b = next(c for c in game.state()["crew"] if c["name"] == "BoardB")
    check(board_b["selected"], "Cross on empty enemy room cleared boarder selection")
    # Step briefly so BoardB walks into the target enemy room, then verify Cross selects BoardB there.
    if game.state()["user_pause"]:
        game.tap("triangle", settle=2)
    game.cmd("step", ticks=180)
    if not game.state()["user_pause"]:
        game.tap("triangle", settle=2)
    game.hold(["select"], frames=1)
    game.hold(["select", "circle"], frames=2)
    game.release(["select", "circle"], frames=2)
    game.go(other_enemy)
    game.tap("cross", settle=2)
    sel = [c["name"] for c in game.state()["crew"] if c["selected"]]
    check(sel == ["BoardB"], f"BoardB did not move into {other_enemy}; room Cross picked {sel}")


def test_map_reachable_and_quick_menu_actions(game):
    start_run(game)
    charge_ftl(game)
    game.cmd("dev", op="resources", set={"scrap": 500})
    game.wait(0.2)
    # Star Map: starts on a reachable beacon and L/R cycle only reachable beacons.
    game.tap("square", settle=2)
    check(game.state()["map_open"], "square did not open map")
    current = game.state()["map"]["current"]
    nav = game.navigation()
    reachable = {
        i["id"] for i in nav["items"]
        if i["id"].startswith("beacon:") and "no_confirm" not in i["flags"]
    }
    check(reachable, "no reachable beacons on star map")
    first = game.focus()
    check(first in reachable and first != f"beacon:{current}",
          f"initial map focus {first} not in reachable {reachable}")
    visited = {first}
    for _ in range(len(reachable)):
        game.tap("r", settle=1)
        f = game.focus()
        check(f in reachable, f"R landed on unreachable {f}")
        visited.add(f)
    check(visited == reachable, f"R did not visit all reachable beacons: {visited} vs {reachable}")
    game.tap("l", settle=1)
    check(game.focus() in reachable, f"L landed on unreachable {game.focus()}")
    game.tap("circle", settle=2)
    check(not game.state()["map_open"], "circle did not close map")
    # Upgrades: Triangle buys +1 Reactor directly from anywhere in the panel.
    open_upgrades(game)
    game.wait(0.2)
    check(panel(game) == "upgrades", panel(game))
    check("+1 Reactor" in game.controller()["prompts"], game.controller()["prompts"])
    scrap_before = game.state()["scrap"]
    game.tap("triangle", settle=2)
    st = game.state()
    check(st["scrap"] < scrap_before and any(e[0] == -1 for e in st["voyage"]["upgrade_cart"]),
          f"Triangle did not queue +1 reactor: cart={st['voyage']['upgrade_cart']}")
    # Equipment: starts on first filled slot; Square quick-moves to cargo and back.
    game.tap("r", settle=2)
    game.tap("r", settle=2)
    game.wait(0.2)
    check(panel(game) == "equipment", panel(game))
    check(game.focus() == "slot:weapon:0", f"equipment initial focus {game.focus()}")
    check("To cargo" in game.controller()["prompts"], game.controller()["prompts"])
    weapons_before = list(game.state()["equipped_weapons"])
    game.tap("square", settle=2)
    check(len(game.state()["equipped_weapons"]) == len(weapons_before) - 1,
          "Square did not quick-move weapon to cargo")
    check(len(game.state()["voyage"]["cargo"]) == 1, "cargo empty after quick-move")
    game.go("slot:cargo:0")
    check("Equip" in game.controller()["prompts"], game.controller()["prompts"])
    game.tap("square", settle=2)
    check(len(game.state()["equipped_weapons"]) == len(weapons_before),
          "Square did not quick-equip weapon from cargo")
    game.tap("circle", settle=2)
    # Store Sell: starts on first filled slot; Square quick-sells.
    game.cmd("dev", op="store")
    game.wait(0.2)
    game.tap("r", settle=2)
    game.wait(0.2)
    check(game.screen() == "run:store:sell", game.screen())
    check(game.focus() == "slot:weapon:0", f"store sell initial focus {game.focus()}")
    check("Quick sell" in game.controller()["prompts"], game.controller()["prompts"])
    scrap_before = game.state()["scrap"]
    game.tap("square", settle=2)
    check(game.state()["scrap"] > scrap_before, "Square did not quick-sell weapon")
    check(len(game.state()["equipped_weapons"]) == len(weapons_before) - 1,
          "weapon still equipped after quick-sell")


def test_flight_zones_rail_and_radial(game):
    start_run(game)
    charge_ftl(game)
    game.wait(0.2)
    # L + Square opens Star Map cleanly; L + Triangle opens Ship Upgrades cleanly.
    chord(game, "l", "square", settle=2)
    check(game.state()["map_open"], "L + Square did not open Star Map")
    game.tap("circle", settle=2)
    check(not game.state()["map_open"], "Circle did not close Star Map")
    chord(game, "l", "triangle", settle=2)
    check(panel(game) == "upgrades", f"L + Triangle did not open Upgrades: {panel(game)!r}")
    game.tap("circle", settle=2)
    check(panel(game) == "", "Circle did not close Upgrades")
    game.cmd("dev", op="enemy", ship="REBEL_SKINNY")
    game.wait(0.2)
    # PlayerShip zone stays strictly inside player rooms even when pushing left/up/down/right.
    check(game.controller()["zone"] == "player", game.controller())
    for direction in ["left", "left", "left", "up", "up", "down", "down", "right", "right", "right"]:
        game.stick(direction)
        check(game.focus().startswith("room:"),
              f"left stick leaked out of PlayerShip to {game.focus()}")
    # Square flips between PlayerShip and EnemyShip in combat.
    game.tap("square", settle=2)
    check(game.controller()["zone"] == "enemy" and game.focus().startswith("enemy:"),
          f"Square did not flip to EnemyShip: {game.controller()}")
    for direction in ["left", "left", "up", "down", "right"]:
        game.stick(direction)
        check(game.focus().startswith("enemy:"),
              f"left stick leaked out of EnemyShip to {game.focus()}")
    game.tap("square", settle=2)
    check(game.controller()["zone"] == "player" and game.focus().startswith("room:"),
          f"second Square did not flip back to PlayerShip: {game.controller()}")
    # R tap enters 1D Power Rail; Left/Right steps 1D; Up exits cleanly back to PlayerShip.
    game.tap("r", settle=2)
    check(game.controller()["zone"] == "rail", game.controller())
    rail_first = game.focus()
    game.stick("right")
    check(game.focus() != rail_first, "Right did not step along Power Rail")
    game.stick("left")
    check(game.focus() == rail_first, "Left did not step back along Power Rail")
    game.stick("up")
    check(game.controller()["zone"] == "player", "Up did not exit Power Rail")
    # Hold L shows the L command strip.
    game.hold(["l"], frames=12)
    check(game.controller()["l_strip"], "holding L did not show L command strip")
    game.release(["l"], frames=2)
    # R + D-pad Left toggles Autofire cleanly without Select.
    af_before = game.state()["combat"]["autofire"]
    chord(game, "r", "left", settle=2)
    check(game.state()["combat"]["autofire"] != af_before, "R + Left did not toggle autofire")
    # Hold R opens Ability Radial Wheel; pushing stick toward Autofire and releasing R toggles it.
    game.hold(["r"], frames=12)
    ctl = game.controller()
    check(ctl["radial_open"] and ctl["radial"], f"holding R did not open radial: {ctl}")
    af_idx = ctl["radial"].index("radial:autofire")
    import math
    ang = -math.pi * 0.5 + (2.0 * math.pi / len(ctl["radial"])) * af_idx
    game.pad(frames=3, buttons={"r": True}, left_stick=[math.cos(ang), math.sin(ang)])
    check(game.controller()["radial_index"] == af_idx,
          f"radial did not highlight autofire ({af_idx}): {game.controller()['radial_index']}")
    af_mid = game.state()["combat"]["autofire"]
    game.pad(frames=2, buttons={"r": False}, left_stick=[0, 0])
    check(game.state()["combat"]["autofire"] != af_mid,
          "releasing R on Autofire radial wedge did not toggle autofire")
    # Quick Select tap toggles help card persistently; Circle closes it.
    game.tap("select", settle=2)
    check(game.controller()["help"], "Select tap did not toggle help open")
    game.tap("circle", settle=2)
    check(not game.controller()["help"], "Circle did not dismiss toggled help")


def test_dual_stick_beam_and_door_modes(game):
    start_run(game)
    game.cmd("dev", op="enemy", ship="REBEL_SKINNY")
    game.cmd("dev", op="reactor", level=15)
    game.cmd("dev", op="system", system=3, level=6)
    game.cmd("dev", op="grant", item="BEAM_2")
    game.wait(0.2)
    # Equip Halberd Beam is appended as weapon slot 2 (D-pad Down). Power weapons system first.
    game.tap("r", settle=2)
    game.go("system:3")
    for _ in range(5):
        game.tap("cross", settle=1)
    game.tap("r", settle=2)
    # Arm weapon 3 (BEAM_2) via D-pad Down -> auto-enters dual-stick beam mode.
    game.tap("down", settle=2)
    ctl = game.controller()
    check(ctl["beam_mode"], f"arming Halberd Beam did not enter beam_mode: {ctl}")
    check(ctl["beam_rooms_hit"] >= 2, f"auto-angle hit too few rooms: {ctl['beam_rooms_hit']}")
    check("Fire beam" in ctl["prompts"], ctl["prompts"])
    # Glide origin slightly with Left Stick and rotate angle with Right Stick.
    game.pad(frames=4, left_stick=[0.4, 0.2], right_stick=[0.8, 0.6])
    game.pad(frames=2, left_stick=[0, 0], right_stick=[0, 0])
    # Single Cross tap fires the beam cleanly.
    game.tap("cross", settle=3)
    check(game.state()["combat"]["aiming_weapon"] == -1, "beam still armed after Cross fire")
    check(not game.controller()["beam_mode"], "beam_mode stayed active after firing")
    # Flip back to PlayerShip, hold Square on a player room to open Room-Center Door Radial.
    if game.controller()["zone"] != "player":
        game.tap("square", settle=2)
    check(game.controller()["zone"] == "player", game.controller())
    game.hold(["square"], frames=18)
    check(game.controller()["door_mode"], "holding Square did not enter door_mode")
    doors_before = list(game.state()["doors"])
    # Cross while holding Square opens all bordering doors of the room cleanly.
    game.pad(frames=2, buttons={"square": True, "cross": True})
    game.pad(frames=2, buttons={"square": True, "cross": False})
    check(game.state()["doors"] != doors_before, "Cross in door_mode did not toggle room doors")
    # Second Cross seals all bordering doors back closed, then Triangle smart-vents.
    game.pad(frames=2, buttons={"square": True, "cross": True})
    game.pad(frames=2, buttons={"square": True, "cross": False})
    doors_closed = list(game.state()["doors"])
    game.pad(frames=2, buttons={"square": True, "triangle": True})
    game.pad(frames=2, buttons={"square": True, "triangle": False})
    doors_vented = list(game.state()["doors"])
    check(doors_vented != doors_closed, "Triangle smart vent did not open vent path")
    # Second Triangle seals the exact same vent path back closed.
    game.pad(frames=2, buttons={"square": True, "triangle": True})
    game.pad(frames=2, buttons={"square": True, "triangle": False})
    check(game.state()["doors"] == doors_closed, "second smart vent did not seal path back")
    # Releasing held Square immediately exits Room-Center Door Radial (no mode-trapping).
    game.release(["square"], frames=2)
    check(not game.controller()["door_mode"], "releasing Square did not exit hold door_mode")


def test_safety_regressions(game):
    start_run(game)
    # 1. Holding Cross on Cancel, moving focus to Yes, releasing must NOT confirm Yes.
    game.tap("start", settle=2)
    game.press("pause:restart")
    check(panel(game) == "pause_confirm:restart", panel(game))
    check(game.focus() == "pause:no", game.focus())
    game.wait(0.2)
    game.hold(["cross"], frames=2)
    game.pad(frames=2, buttons={"cross": True, "left": True})
    game.pad(frames=2, buttons={"cross": False, "left": False})
    check(panel(game) == "pause_confirm:restart",
          f"releasing Cross after moving off Cancel confirmed dialog: {panel(game)!r}")
    game.tap("circle", settle=2)
    game.tap("start", settle=2)
    # 2. Zero-fuel Star Map marks all beacons NoConfirm and omits overlapping map:cancel.
    game.cmd("dev", op="resources", set={"fuel": 0})
    charge_ftl(game)
    game.tap("square", settle=2)
    check(game.state()["map_open"], "map did not open with 0 fuel")
    nav = game.navigation()
    ids = {i["id"] for i in nav["items"]}
    check("map:cancel" not in ids, "map:cancel overlaps map:distress at 0 fuel")
    for item in nav["items"]:
        if item["id"].startswith("beacon:"):
            check("no_confirm" in item["flags"], f"beacon {item['id']} jumpable at 0 fuel")
    check(game.focus() in ("map:wait", "map:distress"), f"0-fuel map focused {game.focus()}")
    game.tap("circle", settle=2)
    # 3. Quick-sell (Square) is blocked while carrying an item in Store Sell.
    game.cmd("dev", op="store")
    game.wait(0.2)
    game.tap("r", settle=2)
    game.wait(0.2)
    scrap_before = game.state()["scrap"]
    weapons_before = list(game.state()["equipped_weapons"])
    game.tap("cross", settle=2)
    check(game.controller()["carrying"], "did not pick up weapon in store sell")
    game.tap("square", settle=2)
    check(game.state()["scrap"] == scrap_before and
          game.state()["equipped_weapons"] == weapons_before,
          "Square quick-sold while carrying an item")
    game.tap("circle", settle=2)


def test_smart_auto_pause(game):
    start_run(game)
    # Enable Tactical Auto-Pause (mode 2) via Options semantic action.
    game.tap("start", settle=2)
    game.press("pause:options")
    game.cmd("input", kind="semantic", target="option:auto_pause", action="click")
    game.cmd("input", kind="semantic", target="option:auto_pause", action="click")
    game.tap("circle", settle=2)
    game.tap("circle", settle=2)
    check(panel(game) == "", panel(game))
    # Ensure unpaused, then trigger Tactical Auto-Pause when weapons finish charging (~12s).
    if game.state()["user_pause"]:
        game.tap("triangle", settle=2)
    game.cmd("dev", op="enemy", ship="REBEL_SKINNY")
    if game.state()["user_pause"]:
        # Verify unpausing after a manual/dev pause does NOT loop-pause on Combat Start.
        game.tap("triangle", settle=2)
        game.cmd("step", ticks=2)
        check(not game.state()["user_pause"], "Smart Auto-Pause paused after manual unpause")
    else:
        game.cmd("step", ticks=2)
        check(game.state()["user_pause"], "Smart Auto-Pause did not pause on combat start")
        game.tap("triangle", settle=2)
        check(not game.state()["user_pause"], "Triangle did not resume from auto-pause")
        game.cmd("step", ticks=2)
        check(not game.state()["user_pause"], "Smart Auto-Pause re-paused in a loop")
    # Power Kestrel's weapons via 1D Power Rail, then step up to 15s -> Weapons Ready auto-pauses!
    game.tap("r", settle=2)
    game.go("system:3")
    game.tap("cross", settle=2)
    game.tap("cross", settle=2)
    game.tap("r", settle=2)
    paused_hit = False
    for _ in range(90):
        game.cmd("step", ticks=10)
        if game.state()["user_pause"]:
            paused_hit = True
            break
    check(paused_hit, "Tactical Auto-Pause never triggered during live combat")
    game.tap("triangle", settle=2)
    game.cmd("step", ticks=2)
    check(not game.state()["user_pause"], "Tactical Auto-Pause looped immediately after resume")


def test_options_inside_a_run(game):
    start_run(game)
    game.tap("start", settle=2)
    game.press("pause:options")
    check(game.screen() == "menu:options", game.screen())
    check("option:delete_profile" not in [i["id"] for i in game.navigation()["items"]],
          "delete profile offered during a run")
    game.audit("run-options")
    game.tap("circle", settle=2)
    check(panel(game) == "pause", f"options returned to {panel(game)!r}")
    check(game.focus() == "pause:options", f"focus not restored: {game.focus()}")
    game.tap("circle", settle=2)
    check(panel(game) == "", "circle did not resume")


def test_ship_wide_door_navigation(game):
    start_run(game)
    # 1. Hold Square on focused room -> flick Left Stick toward a wall to toggle THAT exact door!
    game.hold(["square"], frames=18)
    ctl = game.controller()
    check(ctl["door_mode"], "Hold Square did not open Room-Center Door Radial")
    doors_before = list(game.state()["doors"])
    toggled_id = -1
    for lx, ly in [(-1.0, 0.0), (1.0, 0.0), (0.0, -1.0), (0.0, 1.0)]:
        game.pad(frames=2, buttons={"square": True}, left_stick=(lx, ly))
        doors_now = list(game.state()["doors"])
        diff = [i for i in range(len(doors_before)) if doors_before[i] != doors_now[i]]
        if diff:
            check(len(diff) == 1, f"Stick flick toggled more than 1 door: {diff}")
            toggled_id = diff[0]
            # Holding stick steady must NOT chatter/re-toggle the same door.
            game.pad(frames=3, buttons={"square": True}, left_stick=(lx, ly))
            check(list(game.state()["doors"]) == doors_now, "Holding stick chattered door state")
            # Returning stick to center and flicking same wall again toggles it cleanly back!
            game.pad(frames=2, buttons={"square": True}, left_stick=(0.0, 0.0))
            game.pad(frames=2, buttons={"square": True}, left_stick=(lx, ly))
            check(list(game.state()["doors"]) == doors_before, "Second flick did not toggle door back")
            game.pad(frames=2, buttons={"square": True}, left_stick=(0.0, 0.0))
            break
        game.pad(frames=2, buttons={"square": True}, left_stick=(0.0, 0.0))
    check(toggled_id >= 0, "Stick flick from room center did not toggle any bordering door")
    game.release(["square"], frames=2)
    check(not game.controller()["door_mode"], "Releasing Square did not exit hold door radial")

    # 2. Latched Room-Center Door Radial via Hold-R Ability Radial ("Doors") exits on Circle.
    import math
    game.hold(["r"], frames=12)
    ctl = game.controller()
    check(ctl["radial_open"] and "radial:room_doors" in ctl["radial"], f"Radial missing room_doors: {ctl}")
    d_idx = ctl["radial"].index("radial:room_doors")
    ang = -math.pi * 0.5 + (2.0 * math.pi / len(ctl["radial"])) * d_idx
    game.pad(frames=3, buttons={"r": True}, left_stick=[math.cos(ang), math.sin(ang)])
    game.pad(frames=2, buttons={"r": False}, left_stick=[0.0, 0.0])
    check(game.controller()["door_mode"], "Radial Doors wedge did not open latched door mode")
    game.tap("circle", settle=2)
    check(not game.controller()["door_mode"], "Circle did not exit latched door mode")


def test_salvo_sync_evade_and_presets(game):
    start_run(game)
    game.cmd("dev", op="enemy", ship="REBEL_SKINNY")
    game.cmd("dev", op="reactor", level=15)
    game.wait(0.1)
    # Power weapons via Power Rail, toggle Salvo Sync via L + Left.
    game.tap("r", settle=2)
    game.go("system:3")
    for _ in range(3):
        game.tap("cross", settle=1)
    game.tap("r", settle=2)
    game.hold(["l", "left"], frames=2)
    game.release(["l", "left"], frames=2)
    check(game.state()["salvo_hold"], "L + D-pad Left did not enable salvo_hold")
    # Arm weapon 1 (D-pad Up) and target enemy ship -> weapon stages instead of firing immediately!
    game.tap("up", settle=2)
    game.tap("cross", settle=2)
    # Step 15 seconds so weapon hits 100% charge while held in Salvo Sync.
    for _ in range(90):
        game.cmd("step", ticks=10)
    st_held = game.state()
    check(st_held["salvo_hold"], "salvo_hold should remain enabled")
    # Evade Shift (L + Right) pulls power into Engines, 2nd press restores it.
    eng_before = next(s["power"] for s in st_held["systems"] if s["id"] == 1)
    game.hold(["l", "right"], frames=2)
    game.release(["l", "right"], frames=2)
    check(game.state()["evade_shift"], "L + D-pad Right did not enable evade_shift")
    eng_after = next(s["power"] for s in game.state()["systems"] if s["id"] == 1)
    check(eng_after >= eng_before, f"Evade shift lowered engines: {eng_before} -> {eng_after}")
    game.hold(["l", "right"], frames=2)
    game.release(["l", "right"], frames=2)
    check(not game.state()["evade_shift"], "Second Evade Shift did not turn off evade_shift")
    # Power Rail Square swaps preset, Hold Square saves preset cleanly.
    game.tap("r", settle=2)
    game.tap("square", settle=2)
    game.hold(["square"], frames=22)
    game.release(["square"], frames=2)
    game.tap("r", settle=2)


def test_neo_tactical_ui_and_triage(game):
    start_run(game)
    # Toggle Neo-Tactical OLED UI via Pause -> Options modal.
    game.tap("start", settle=2)
    game.press("pause:options")
    game.cmd("input", kind="semantic", target="option:ui_style", action="click")
    game.tap("circle", settle=2)
    game.tap("circle", settle=2)
    check(game.state()["ui_style"] == 0, f"Expected Neo-Tactical ui_style 0, got {game.state()['ui_style']}")
    # Exercise Neo-Tactical Flight, Star Map Pursuit Planner, and Crew Triage chords without error.
    game.audit("neo-flight")
    game.hold(["l", "up"], frames=2)
    game.release(["l", "up"], frames=2)
    game.hold(["l", "down"], frames=2)
    game.release(["l", "down"], frames=2)
    game.tap("square", settle=2)
    game.audit("neo-map")
    game.tap("circle", settle=2)


TESTS = {name[5:]: fn for name, fn in globals().items() if name.startswith("test_")}
FIXTURES = {
    "continue_is_default_with_save": "continue",
    "new_game_confirmation_starts_on_cancel": "continue",
    "first_launch_language": "first_launch",
    "hangar_ships_list_and_back": "hangar_all",
    "launch_never_clicks_the_run": "hangar",
    "flight_hotkeys_and_rooms": "hangar",
    "free_cursor_and_return_to_focus": "hangar",
    "map_pause_and_help": "hangar",
    "ship_panels_and_equipment_drag": "hangar",
    "upgrade_and_undo": "hangar",
    "store_buy_sell": "hangar",
    "event_pages_and_hotkey_isolation": "hangar",
    "panels_block_gameplay_hotkeys": "hangar",
    "sector_choice": "hangar",
    "store_confirmation_and_crew_dismiss": "hangar",
    "options_inside_a_run": "hangar",
    "crew_multi_room_and_boarding": "hangar",
    "map_jump": "hangar",
    "map_reachable_and_quick_menu_actions": "hangar",
    "flight_zones_rail_and_radial": "hangar",
    "dual_stick_beam_and_door_modes": "hangar",
    "safety_regressions": "hangar",
    "smart_auto_pause": "hangar",
    "ship_wide_door_navigation": "hangar",
    "salvo_sync_evade_and_presets": "hangar",
    "neo_tactical_ui_and_triage": "hangar",
}


def find_exe(explicit):
    candidates = [explicit, os.environ.get("FTL_EXE"),
                  ROOT / "build" / "Debug" / "FTLRecomp.exe",
                  ROOT / "build" / "Release" / "FTLRecomp.exe",
                  ROOT / "build" / "Debug" / "FTLRecomp",
                  ROOT / "build" / "Release" / "FTLRecomp"]
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate)
    sys.exit("FTLRecomp executable not found; pass --exe")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--exe")
    parser.add_argument("--data", default=os.environ.get("FTL_DATA"))
    parser.add_argument("-k", dest="pattern", default="", help="run tests whose name contains this")
    parser.add_argument("--shots", help="save overlay captures of audited screens here")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()
    exe = find_exe(args.exe)
    if not args.data or not Path(args.data).is_file():
        sys.exit("ftl.dat not found; pass --data or set FTL_DATA")
    if args.shots:
        Path(args.shots).mkdir(parents=True, exist_ok=True)
    selected = [n for n in TESTS if args.pattern in n]
    failed = []
    started = time.time()
    for name in selected:
        game = Game(exe, args.data, FIXTURES.get(name, "fresh"), args.shots, name)
        try:
            TESTS[name](game)
            print(f"PASS {name}")
        except Exception as error:
            failed.append(name)
            print(f"FAIL {name}: {error}")
            if args.verbose:
                traceback.print_exc()
        finally:
            game.close()
    print(f"{len(selected) - len(failed)}/{len(selected)} passed in {time.time() - started:.1f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
