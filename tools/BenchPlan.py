"""Finite stationary trials. Only tdinspect and tdcheck take local world images."""
from dataclasses import asdict, dataclass
from MotionTiming import DISPLAY_RATES
from SessionEvidence import RIGS

MODEL = "timing-rig-1"
# Ignore shader warmup and leave one second for trailing GPU timestamps.
START, END = 4, 29
RATE_TAG = {rate: tag for tag, rate in DISPLAY_RATES.items()}
# Each trace reserves 20 MiB plus 4 MiB of copy events. Also reserve log
# rollover, receipts, short reports and slack. Budget tdinspect separately.
MIB = 1 << 20
BASE = ("pan", "fixedpx", "actors", "copytime", "splitguard", "contactturn", "surplus",
        "phasecapture", "tailmask", "demandpose", "residentjoints", "columns", "sustained",
        "turnrest")
# A reviewed change to this list needs a corresponding evidence check.
DESKTOP_TESTS = {"flush": ("paceflush",1), "desktop60": ("pace60hz",17), "desktop30": ("pace30",30),
                 "desktop22": ("pace22",22)}
# Diagnostic arms carry the same limiter and observation schema.
STAGE_MODEL = "stage-v2"
STAGE_TESTS = {"lightmarks":30, "lightmarksNative":0, "lightmarksAdmission":0}
VARIANTS = {**{name:("lightmarks",) for name in STAGE_TESTS}, "same": (), "one": ("singlelead",), "slots": ("slotbudget",),
            "demand": ("ondemand",), "demandSlots": ("ondemand","slotbudget"),
            "blank": ("hudblank",), "demandBlank": ("ondemand","hudblank"),
            "hudproof": ("hudproof",),
            "truedepth": ("truedepth",),
            "tdinspect": ("truedepth",),
            "tdcheck": ("truedepth",),
            "windowstudy": ("windowstudy",),
            "both": ("singlelead", "slotbudget"),
            **{name:(marker,) for name,(marker,_) in DESKTOP_TESTS.items()}}
SUITES = {
    "quick": ("frame:90:60",),
    "scale": ("frame:90:60", "frame:90:70", "frame:90:100"),
    "range": ("compact:72:100", "tall:120:100", "frame:90:100"),
    "refresh": ("frame:80:60", "frame:90:60", "frame:144:60"),
}


@dataclass(frozen=True)
class View:
    rig: str
    hz: int
    scale: int

    @classmethod
    def parse(cls, text):
        try:
            name, hz, scale = text.split(":")
            item = cls(name, int(hz), int(scale))
        except (ValueError, AttributeError) as error:
            raise ValueError("Use rig:Hz:percent, for example frame:90:60") from error
        if (name not in RIGS or item.hz not in RATE_TAG or item.scale not in range(50, 101, 5)
                or str(item) != text):
            raise ValueError(f"Unsupported view {text}")
        return item

    def __str__(self):
        return f"{self.rig}:{self.hz}:{self.scale}"

    def extent(self):
        _, w, h = RIGS[self.rig]
        return f"{w*self.scale//100}x{h*self.scale//100}"


def design(target, variant="same", suite="quick", views=None, *, repeat=False, reverse=False,
           strict=False, orbit=False, glance=False, player=False):
    if type(target) is not int or not 0 < target <= 0xffffffff:
        raise ValueError("A nonzero numeric map ID is required")
    if variant not in VARIANTS or suite not in SUITES:
        raise ValueError("Unknown trial or suite")
    if player and variant!="same":
        raise ValueError("A player comparison uses a single committed renderer for the whole launch")
    hybrid=variant in ("truedepth","tdinspect","tdcheck")
    if views is not None and (suite != "quick" or not 1 <= len(views) <= 3):
        raise ValueError("Choose one suite or one to three explicit views")
    specs = [View.parse(x) for x in (views if views is not None else SUITES[suite])]
    pictures=variant in ("tdinspect","tdcheck")
    if variant=="tdcheck" and (repeat or reverse):
        raise ValueError("One untimed center check only")
    if pictures and (list(map(str,specs))!=["frame:90:60"] or not (strict and glance)):
        raise ValueError("Center inspection requires a single 60% Frame with --strict and --glance")
    if len(set(specs)) != len(specs) or (repeat and len(specs) != 1):
        raise ValueError("Use a single view with --repeat for a reversed confirmation")
    staged = variant in STAGE_TESTS
    if staged and (len(specs)!=1 or specs[0].rig!="frame" or specs[0].hz!=90 or
                   not (repeat and strict and glance) or orbit or player):
        raise ValueError("Stage observations need one frame:90 view, --repeat --strict --glance")
    windows = variant == "windowstudy"
    timed = variant == "desktop22"
    if timed and (list(map(str,specs))!=["frame:90:100"] or not (repeat and strict and glance) or orbit):
        raise ValueError("Orbit timing requires frame:90:100 with --strict --repeat --glance, Fixed only")
    if windows and (list(map(str,specs))!=["frame:90:60"] or glance or orbit or reverse or not strict):
        raise ValueError("Window study uses frame:90:60 with --strict and optional --repeat")
    proof = variant == "hudproof"
    if proof and (len(specs)!=1 or repeat or reverse):
        raise ValueError("HUD output comparison uses one view and one untimed take")
    # Never mix clocks or eye scales *within* an A/B pair. Alternate which
    # arm comes first. A second launch with --reverse balances a sweep.
    pairs = specs * (2 if repeat else 1)
    takes, markers = [], ["worker"] + (["orbit"] if orbit else [])
    if hybrid:
        markers.append("tdcompare")
    for index, view in enumerate(pairs):
        order="V" if proof else "BA" if bool(index % 2) != reverse else "AB"
        if variant=="tdcheck":
            order="V"
        elif pictures and index==len(pairs)-1:
            order+="V"
        for arm in order:
            flags = ([] if player else list(BASE)) + [RATE_TAG[view.hz], f"scale{view.scale}"]
            if view.rig != "frame":
                flags.append(view.rig)
            if not player and 60/.74 < view.hz <= 100:  # Match SourceRate::playerWindow.
                flags.append("displayrate")
            if strict:
                flags.append("fenceclock")
            if glance:
                flags.append("glance")
            if timed:
                flags.append("orbitclock")
            if windows:
                flags.append("windowstudy")
            elif staged:
                if STAGE_TESTS[variant]:
                    flags.append("pace30")
                if variant=="lightmarksAdmission":
                    flags.append("admittrace")
                flags.append("lightmarks" if arm=="B" else "stagetime")
            elif arm in ("B","V"):
                flags.extend(VARIANTS[variant])
                if pictures and arm=="V":
                    flags.append("tdpixels")
            number = len(takes)+1
            markers.extend(f"{tag}-{number:02}" for tag in flags)
            takes.append(dict(arm=arm, pair=index+1, **asdict(view), extent=view.extent()))
    return dict(model=MODEL, requestedMap=target, variant=variant, views=list(map(str, specs)),
                **({"player":True} if player else {}),
                **({"glance":True} if glance else {}),
                repeat=repeat, reverse=reverse, strict=strict, orbit=orbit,
                **({"stageSchema":STAGE_MODEL} if staged else {}),
                maxBytes=(64+len(takes)*(36 if windows else 25 if staged or timed else 24)+(108 if pictures else 0))*MIB,
                markers=markers, takes=takes,
                scalePercent=[t["scale"] for t in takes])


def validate(plan):
    if plan.get("model") != MODEL:
        raise ValueError("Incompatible measurement model")
    flags = {key: plan[key] for key in ("repeat", "reverse", "strict", "orbit")}
    flags["glance"]=plan.get("glance",False)
    flags["player"]=plan.get("player",False)
    if (not all(type(item) is bool for item in flags.values()) or
            plan != design(plan["requestedMap"], plan["variant"], views=plan["views"], **flags)):
        raise ValueError("Inconsistent trial plan")


def describe(plan):
    validate(plan)
    arms="same player revision, no experimental switches" if plan.get("player") else f"A stock / B {plan['variant']}"
    if plan["variant"] in STAGE_TESTS:
        arms = (f"{STAGE_MODEL} {plan['variant']} A existing / B children, "
                f"both limit code {STAGE_TESTS[plan['variant']]}, diagnostic only")
    if plan['variant']=='hudproof':
        arms="verify HUD output on the same game frames, no timing verdict"
    if plan['variant']=='windowstudy':
        arms="inspect late interface geometry only, no timing verdict"
    if plan['variant']=='desktop22':
        arms="A stock / B 22 ms, camera handoffs in both, diagnostic only"
    if plan["variant"]=="tdcheck":
        arms="True Depth local stereo only, no timed takes, strict ownership"
    if plan['variant']=='tdinspect':
        arms="True VR / True Depth + separate V local pre-HUD images, excluded from timing"
    print(f"{MODEL}  map {plan['requestedMap']}  {'Orbit' if plan['orbit'] else 'Fixed'}  "
          f"{'one-slot' if plan['strict'] else 'ordinary'}  {arms}")
    print("60/120/200 deg/s glances" if plan.get("glance") else "circle and continuous turn")
    for i, take in enumerate(plan["takes"], 1):
        print(f"{i:02} {take['arm']}  {take['rig']:<8} {take['hz']:3} Hz  "
              f"{take['scale']:3}%  {take['extent']} per eye")
    print(f"At most {plan['maxBytes']//MIB} MiB reserved. {len(plan['takes'])*30} s of measurements.")
