"""Read gw2vr-effect-census.txt (rig switch "effect-census", tests/EffectCensus.h).

    python tools/effect_census.py <file> [quiet series] [effect series]

Without series numbers it lists the series in the file. With two, it names
the kinds of draw that the second series has and the first has not (or has
fewer of), and says for each what the add-on did with it. A kind is one
vertex program, pixel program, depth state and blend state; programs are
told apart by their address, so both series must come from one game session.
"""
import collections
import re
import sys

WAYS = {0: "left as the game painted it, not drawn again", 1: "drawn again, alpha", 2: "drawn again, premultiplied",
        3: "drawn again, additive with alpha", 4: "drawn again, additive", 5: "drawn again with the game's own factors"}
HEAD = re.compile(r"^scene (\d+) of series (\d+): (\d+) draws")
BLEND = re.compile(r"blend=(\d) (\d+)>(\d+) op(\d+) \((\d+)>(\d+) op(\d+)\)")


def field(text, name, default=""):
    found = re.search(r"(?:^|[ |])" + re.escape(name) + r"=(\S+)", text)
    return found.group(1) if found else default


def read(path):
    series = collections.defaultdict(list)  # number -> scenes, each a list of draws
    scene = None
    with open(path, encoding="utf-8", errors="replace") as lines:
        for line in lines:
            line = line.rstrip("\n")
            head = HEAD.match(line)
            if head:
                scene = []
                series[int(head.group(2))].append(scene)
                continue
            if scene is None or line.startswith("--") or " | " not in line:
                continue
            game, taken = line.split(" | ", 1)
            blend = BLEND.search(game)
            draw = {
                "line": line, "n": int(field(game, "n", "0")), "z": field(game, "z"), "stencil": field(game, "stencil"),
                "blend": blend.group(0) if blend else "blend=?", "write": field(game, "write"),
                "scene": field(game, "scene"), "vs": field(game, "vs"), "ps": field(game, "ps"),
                "mark": field(taken, "mark") == "1", "taken": field(taken, "taken") == "1",
                "see": field(taken, "see-through") == "1", "way": int(field(taken, "way", "0")),
                "material": field(taken, "material") == "1", "refused": field(taken, "refused", "0"),
                "plain": field(taken, "plain", "0"),
            }
            draw["kind"] = (draw["vs"], draw["ps"], draw["z"], draw["stencil"], draw["blend"], draw["write"], draw["scene"])
            scene.append(draw)
    return series


def fate(draw):
    if draw["mark"]:
        return "a ground mark: carried by its colour before and after"
    if not draw["taken"]:
        if draw["scene"] != "1":
            return "NOT TAKEN: drawn into another picture than the scene"
        return "NOT TAKEN by the add-on: only the game's flat paint can show it"
    if not draw["see"]:
        return "taken as solid scenery"
    text = WAYS.get(draw["way"], "way %d" % draw["way"])
    if draw["way"] and not draw["material"]:
        text += ", but WITHOUT its material"
    elif draw["way"] and (draw["plain"] != "0" or draw["refused"] != "0"):
        text += ", with a plain stand-in for its pixel program (refused %s)" % draw["refused"]
    return text


def most(scenes):
    count = collections.Counter()
    example = {}
    for scene in scenes:
        here = collections.Counter(d["kind"] for d in scene)
        for kind, n in here.items():
            count[kind] = max(count[kind], n)
        for d in scene:
            example.setdefault(d["kind"], d)
    return count, example


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    series = read(argv[1])
    if len(argv) < 4:
        for number in sorted(series):
            scenes = series[number]
            print("series %d: %d scenes, %s draws" % (number, len(scenes), ", ".join(str(len(s)) for s in scenes)))
        return 0
    quiet, effect = most(series[int(argv[2])]), most(series[int(argv[3])])
    new = [(kind, n - quiet[0][kind]) for kind, n in effect[0].items() if n > quiet[0][kind]]
    new.sort(key=lambda item: -effect[1][item[0]]["n"])
    print("%d kinds of draw are new or more frequent in series %s than in series %s:" % (len(new), argv[3], argv[2]))
    for kind, extra in new:
        draw = effect[1][kind]
        print("\n+%d  %s\n    %s" % (extra, fate(draw), draw["line"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
