# GW2VR wordmark

[GW2VR.svg](GW2VR.svg) is the white and cyan wordmark used in the presentation overlay. [ProForever.svg](ProForever.svg) supplies the smaller gold tag. Both designs use outlined letters with a 10° forward slant and need no font installation.

* [Brand.h](../../src/Brand.h) places the wordmark in the existing ImGui title and small menus. It reads the host snapshot on every draw. Only `Access::ProForever` adds the tag. This code never grants access, starts a service or opens a store.
* The in-game button uses the original light headset silhouette, with a brighter hover state. Its tooltip and shortcut menu carry the wordmark. Small Windows setup icons use the cyan VR letters. At 48 pixels and above they stack GW2 above VR. These shared icons are independent of any account.
* [ProMenu](../../tests/ProMenuTests.cpp) checks the actual draw list, interaction and state changes. [Stage](../../tests/StageTests.cpp) checks the image sent to both simulated eyes. [MenuShots](../../tools/MenuShots.cpp) renders the menu with and without the tag at several display scales.

## Updating the art

The normal build uses the checked-in mesh and Windows icon. For an artwork change, edit the two SVGs, then run from the repository root.

```text
python -B tools/Brand.py
node tools/BrandIcon.cjs
python -B tools/Brand.py --check
node tools/BrandIcon.cjs --check
```

The mesh generator uses fontTools 4.65, NumPy and mapbox-earcut 2.1. The icon compiler uses sharp 0.35.6. Keep the five wordmark paths in reading order and verify the separate two-letter crop if you change the viewBox or letter positions. The two outputs are `src/BrandMesh.inl` and `installer/setup.ico`. The SVGs use solid fills, translation, horizontal skew, closed contours and quadratic corners. Inspect the light strokes, the holes inside the letters and the gap before the tag at actual size before shipping.
