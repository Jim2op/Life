"""Generates the body and face slider catalogues (sub-plan 01 §4 "Body sliders", M8).

Writes data/specs/body_sliders.json (~40 hand-picked body sliders, table below) and
data/specs/face_sliders.json (one slider per face category in MakeHuman's targets/target.json,
plus the ancestry blend). Every target a slider drives is checked against the fetched MakeHuman data
(data/source/makehuman/mpfb2_data/targets/, CC0), so a catalogue never references a missing file.

Catalogue entry:
  key        DNA key (-1..1, default 0)
  group      UI group (dev slider panel)
  name       display name
  region     body/face region for drag sculpting (M12)
  symmetric  true if one value drives both sides
  minus/plus [{target, weight}] MakeHuman targets (path under targets/, no extension) blended by
             max(0, -v) / max(0, v)
  macro      instead of minus/plus: a MakeHuman macro variable (height, weight, muscle, proportions,
             cupsize, firmness, race:<name>) solved by the shape solver from macro.json
  range      optional realism limits (part of the realism clamp): for minus/plus sliders the
             effect at -1 and +1 ([-0.6, 0.6] = 60% of the target); for macro sliders the macro value
             at -1 and +1 (0 always maps to MakeHuman's neutral 0.5)

Usage: python -I tools/scripts/gen_slider_catalogues.py
Standard library only; Windows and Linux. Output is deterministic (sorted, fixed formatting).
"""
import json
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
TARGETS = os.path.join(ROOT, "data", "source", "makehuman", "mpfb2_data", "targets")
OUT = os.path.join(ROOT, "data", "specs")


def t(path, w=1.0):
    return {"target": path, "weight": w}


def sides(path_fmt, w=1.0):
    """Both sides of a sided target: path_fmt contains '{s}' for 'l'/'r'."""
    return [t(path_fmt.format(s="l"), w), t(path_fmt.format(s="r"), w)]


def pair(key, group, name, region, minus, plus, symmetric=True):
    return {"key": key, "group": group, "name": name, "region": region, "symmetric": symmetric,
            "minus": minus, "plus": plus}


def macro(key, group, name, region, var, rng=None):
    e = {"key": key, "group": group, "name": name, "region": region, "symmetric": True, "macro": var}
    if rng:
        e["range"] = rng
    return e


def limit(entry, lo, hi):
    entry["range"] = [lo, hi]
    return entry


# fmt: off
BODY = [
    # Overall
    # MakeHuman's full height range is 1.36-2.45 m (male); 0.25..0.69 keeps it to ~1.55-2.0 m.
    macro("height", "overall", "Height", "overall", "height", [0.25, 0.69]),
    macro("fat", "overall", "Weight / fat", "overall", "weight"),
    macro("muscle", "overall", "Muscle", "overall", "muscle"),
    macro("proportions", "overall", "Proportions", "overall", "proportions"),
    pair("frame", "overall", "Body frame (narrow - broad)", "overall",
         [t("torso/torso-scale-horiz-decr", 0.6), t("hip/hip-scale-horiz-decr", 0.4)],
         [t("torso/torso-scale-horiz-incr", 0.6), t("hip/hip-scale-horiz-incr", 0.4)]),
    pair("leg.length", "overall", "Leg length vs torso", "legs",
         [t("legs/upperlegs-height-decr"), t("legs/lowerlegs-height-decr")],
         [t("legs/upperlegs-height-incr"), t("legs/lowerlegs-height-incr")]),
    # Upper body
    pair("neck.length", "upper_body", "Neck length", "neck", [t("neck/measure-neck-height-decr")], [t("neck/measure-neck-height-incr")]),
    pair("neck.thickness", "upper_body", "Neck thickness", "neck", [t("neck/measure-neck-circ-decr")], [t("neck/measure-neck-circ-incr")]),
    pair("shoulder.width", "upper_body", "Shoulder width", "shoulders", [t("torso/measure-shoulder-dist-decr")], [t("torso/measure-shoulder-dist-incr")]),
    pair("shoulder.muscle", "upper_body", "Shoulder muscle", "shoulders", sides("arms/{s}-upperarm-shoulder-muscle-decr"), sides("arms/{s}-upperarm-shoulder-muscle-incr")),
    pair("torso.vshape", "upper_body", "V-shape", "chest", [t("torso/torso-vshape-decr")], [t("torso/torso-vshape-incr")]),
    pair("torso.length", "upper_body", "Torso length", "chest", [t("torso/measure-napetowaist-dist-decr")], [t("torso/measure-napetowaist-dist-incr")]),
    pair("chest.width", "upper_body", "Chest width", "chest", [t("torso/torso-scale-horiz-decr")], [t("torso/torso-scale-horiz-incr")]),
    pair("chest.depth", "upper_body", "Chest depth", "chest", [t("torso/torso-scale-depth-decr")], [t("torso/torso-scale-depth-incr")]),
    pair("pectorals", "upper_body", "Pectorals", "chest", [t("torso/torso-muscle-pectoral-decr")], [t("torso/torso-muscle-pectoral-incr")]),
    macro("chest.size", "upper_body", "Chest / breast size", "chest", "cupsize", [0.2, 1.0]),
    macro("breast.firmness", "upper_body", "Breast firmness", "chest", "firmness"),
    pair("breast.lift", "upper_body", "Breast lift", "chest", [t("breast/breast-trans-down")], [t("breast/breast-trans-up")]),
    pair("breast.spacing", "upper_body", "Breast spacing", "chest", [t("breast/breast-dist-decr")], [t("breast/breast-dist-incr")]),
    pair("back.width", "upper_body", "Back width", "back", [t("torso/torso-muscle-dorsi-decr")], [t("torso/torso-muscle-dorsi-incr")]),
    pair("belly.size", "upper_body", "Belly size", "belly", [t("stomach/stomach-pregnant-decr")], [t("stomach/stomach-pregnant-incr")]),
    pair("waist.width", "upper_body", "Waist width", "waist", [t("torso/measure-waist-circ-decr")], [t("torso/measure-waist-circ-incr")]),
    # Arms
    pair("arm.length", "arms", "Arm length", "arms",
         [t("arms/measure-upperarm-length-decr"), t("arms/measure-lowerarm-length-decr")],
         [t("arms/measure-upperarm-length-incr"), t("arms/measure-lowerarm-length-incr")]),
    pair("upperarm.thickness", "arms", "Upper arm thickness", "upper_arms", [t("arms/measure-upperarm-circ-decr")], [t("arms/measure-upperarm-circ-incr")]),
    pair("upperarm.muscle", "arms", "Upper arm muscle", "upper_arms", sides("arms/{s}-upperarm-muscle-decr"), sides("arms/{s}-upperarm-muscle-incr")),
    pair("forearm.thickness", "arms", "Forearm thickness", "forearms", sides("arms/{s}-lowerarm-fat-decr"), sides("arms/{s}-lowerarm-fat-incr")),
    pair("forearm.muscle", "arms", "Forearm muscle", "forearms", sides("arms/{s}-lowerarm-muscle-decr"), sides("arms/{s}-lowerarm-muscle-incr")),
    pair("wrist.thickness", "arms", "Wrist thickness", "hands", [t("hands/measure-wrist-circ-decr")], [t("hands/measure-wrist-circ-incr")]),
    limit(pair("hand.size", "arms", "Hand size", "hands", sides("hands/{s}-hand-scale-decr"), sides("hands/{s}-hand-scale-incr")), -0.7, 1.0),
    pair("finger.length", "arms", "Finger length", "hands", sides("hands/{s}-hand-fingers-length-decr"), sides("hands/{s}-hand-fingers-length-incr")),
    # Lower body
    pair("hip.width", "lower_body", "Hip width", "hips", [t("hip/hip-scale-horiz-decr")], [t("hip/hip-scale-horiz-incr")]),
    pair("hip.depth", "lower_body", "Hip depth", "hips", [t("hip/hip-scale-depth-decr")], [t("hip/hip-scale-depth-incr")]),
    pair("glute.size", "lower_body", "Glute size", "glutes", [t("buttocks/buttocks-volume-decr")], [t("buttocks/buttocks-volume-incr")]),
    pair("thigh.thickness", "lower_body", "Thigh thickness", "thighs", [t("legs/measure-thigh-circ-decr")], [t("legs/measure-thigh-circ-incr")]),
    pair("thigh.muscle", "lower_body", "Thigh muscle", "thighs", sides("legs/{s}-upperleg-muscle-decr"), sides("legs/{s}-upperleg-muscle-incr")),
    pair("calf.thickness", "lower_body", "Calf thickness", "calves", [t("legs/measure-calf-circ-decr")], [t("legs/measure-calf-circ-incr")]),
    pair("calf.muscle", "lower_body", "Calf muscle", "calves", sides("legs/{s}-lowerleg-muscle-decr"), sides("legs/{s}-lowerleg-muscle-incr")),
    pair("knee.shape", "lower_body", "Knee shape", "knees", [t("legs/measure-knee-circ-decr")], [t("legs/measure-knee-circ-incr")]),
    pair("leg.valgus", "lower_body", "Knees in / out", "knees", sides("legs/{s}-leg-valgus-decr"), sides("legs/{s}-leg-valgus-incr")),
    pair("ankle.thickness", "lower_body", "Ankle thickness", "feet", [t("feet/measure-ankle-circ-decr")], [t("feet/measure-ankle-circ-incr")]),
    limit(pair("foot.size", "lower_body", "Foot size", "feet", sides("feet/{s}-foot-scale-decr"), sides("feet/{s}-foot-scale-incr")), -0.6, 0.6),
    # Head-body
    pair("head.size", "head_body", "Head size", "head",
         [t("head/head-scale-vert-decr", 1 / 3), t("head/head-scale-horiz-decr", 1 / 3), t("head/head-scale-depth-decr", 1 / 3)],
         [t("head/head-scale-vert-incr", 1 / 3), t("head/head-scale-horiz-incr", 1 / 3), t("head/head-scale-depth-incr", 1 / 3)]),
]
# fmt: on

# Realism limits for face sliders (effect at -1 / +1), measured on the cooked MakeHuman body: the
# largest strength at which the slider alone folds no triangle (both sexes, ages 18/45/90), minus a
# 10% margin. Ears and mouth corners are tightly curled geometry that some MakeHuman targets fold
# at full strength. Re-measure with the "safe ranges" check in tests/unit/character/test_shape_mesh.cpp
# after changing the base mesh or targets. Body sliders keep their full range: BodyBuilder's fold
# repair fixes their few tiny folds (groin crease, nail beds, toes).
FACE_RANGES = {
    "head.back_scale_depth": [-0.50, 1.00], "head.square": [-1.00, 0.60], "head.triangular": [-1.00, 0.45],
    "eyebrows.angle_up": [-1.00, 0.65], "eyes.bag_height": [-0.65, 1.00], "eyes.height1": [-0.75, 1.00],
    "eyes.height3": [-0.55, 1.00], "nose.flaring": [-0.75, 1.00], "nose.scale_depth": [-0.80, 1.00],
    "mouth.lowerlip_volume": [-0.70, 1.00], "mouth.lowerlip_width": [-0.70, 0.35], "mouth.scale_horiz": [-0.65, 0.80],
    "mouth.scale_vert": [-0.75, 1.00], "mouth.trans_forward": [-1.00, 0.80], "mouth.trans_up": [-0.80, 1.00],
    "mouth.trans_out": [-1.00, 0.25], "cheek.trans_up": [-1.00, 0.85], "cheek.volume": [-0.55, 1.00],
    "chin.prognathism": [-0.75, 0.65], "ears.flap": [-1.00, 0.60], "ears.lobe": [-0.70, 1.00],
    "ears.scale": [-0.25, 1.00], "ears.scale_depth": [-0.25, 1.00], "ears.shape_triangle": [-0.15, 0.10],
    "ears.shape_round": [-1.00, 0.35], "ears.wing": [-0.45, 0.70],
}

FACE_GROUPS = ["head", "forehead", "eyebrows", "eyes", "nose", "mouth", "cheek", "chin", "ears"]
FACE_REGION = {"head": "head_shape", "forehead": "forehead", "eyebrows": "brows", "eyes": "eyes", "nose": "nose",
               "mouth": "mouth", "cheek": "cheeks", "chin": "jaw", "ears": "ears"}
# Category name prefixes MakeHuman repeats inside each group ("nose-width1-decr-incr" -> "width1").
PREFIXES = ("head-", "forehead-", "eyebrows-", "eye-", "nose-", "mouth-", "cheek-", "chin-", "ear-")
# Already a body slider: don't duplicate head size / fat / age in the face catalogue.
SKIP_FACE = {"head-scale-vert-decr-incr", "head-scale-horiz-decr-incr", "head-scale-depth-decr-incr",
             "head-fat-decr-incr", "head-age-decr-incr"}


def face_key(group, name, has_opposites):
    parts = name
    if has_opposites:
        tokens = name.split("-")
        # "decr-incr" is dropped; other pairs keep the + word so axes stay distinct
        # ("head-trans-down-up" -> "trans_up", "nose-curve-concave-convex" -> "curve_convex").
        parts = "-".join(tokens[:-2] if tokens[-2:] == ["decr", "incr"] else tokens[:-2] + tokens[-1:])
    for p in PREFIXES:
        if parts.startswith(p):
            parts = parts[len(p):]
            break
    label = parts.replace("-", "_") or name.replace("-", "_")
    return f"{group}.{label}", label.replace("_", " ").capitalize()


def face_catalogue():
    meta = json.load(open(os.path.join(TARGETS, "target.json"), encoding="utf-8"))
    out = []
    for group in FACE_GROUPS:
        for cat in sorted(meta[group]["categories"], key=lambda c: c["name"]):
            if cat["name"] in SKIP_FACE:
                continue
            opp = cat.get("opposites", {})
            has_opp = any(opp.get(k) for k in ("negative-unsided", "positive-unsided", "negative-left", "positive-left"))
            key, name = face_key(group, cat["name"], has_opp)
            entry = {"key": key, "group": "face_" + group, "name": name, "region": FACE_REGION[group], "symmetric": True}
            if has_opp:
                if cat.get("has_left_and_right"):
                    entry["minus"] = [t(f"{group}/{opp['negative-left']}"), t(f"{group}/{opp['negative-right']}")]
                    entry["plus"] = [t(f"{group}/{opp['positive-left']}"), t(f"{group}/{opp['positive-right']}")]
                else:
                    entry["minus"] = [t(f"{group}/{opp['negative-unsided']}")]
                    entry["plus"] = [t(f"{group}/{opp['positive-unsided']}")]
            else:  # one-directional shape (e.g. head-oval): only the + side moves
                entry["minus"] = []
                entry["plus"] = [t(f"{group}/{n}") for n in sorted(cat["targets"])]
            if key in FACE_RANGES:
                entry["range"] = FACE_RANGES[key]
            out.append(entry)
    missing = set(FACE_RANGES) - {e["key"] for e in out}
    assert not missing, f"FACE_RANGES names unknown sliders: {missing}"
    for race in ("african", "asian", "caucasian"):
        out.append(macro(f"ancestry.{race}", "face_ancestry", f"Ancestry blend: {race}", "head_shape", f"race:{race}"))
    return out


def check(catalogue, label):
    keys = set()
    for e in catalogue:
        assert e["key"] not in keys, f"{label}: duplicate key {e['key']}"
        keys.add(e["key"])
        for side in ("minus", "plus"):
            for ref in e.get(side, []):
                path = os.path.join(TARGETS, *ref["target"].split("/")) + ".target.gz"
                if not os.path.exists(path):
                    sys.exit(f"{label}: {e['key']} references missing target {ref['target']}")
    return len(catalogue)


def write(name, sliders, source_note):
    doc = {"version": 1, "generated_by": "tools/scripts/gen_slider_catalogues.py", "source": source_note,
           "sliders": sliders}
    path = os.path.join(OUT, name)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(doc, f, indent=1, sort_keys=False)
        f.write("\n")
    print(f"{name}: {len(sliders)} sliders")


def main():
    if not os.path.isdir(TARGETS):
        sys.exit("MakeHuman data missing: run tools/scripts/fetch_makehuman.py first")
    os.makedirs(OUT, exist_ok=True)
    face = face_catalogue()
    check(BODY, "body")
    check(face, "face")
    overlap = {e["key"] for e in BODY} & {e["key"] for e in face}
    assert not overlap, overlap
    note = "MakeHuman/MPFB2 v2.0.18 targets (CC0)"
    write("body_sliders.json", BODY, note)
    write("face_sliders.json", face, note + ", categories from targets/target.json")


if __name__ == "__main__":
    main()
