#pragma once
#include "LiveSwitch.h"

namespace vr::switches {
// What the game's own picture does not show is lit by an estimate: ground
// behind a pillar or a person, everything beyond the edge of that picture.
// The game camera swings around the character, a metre for four degrees of
// the head, so with every new scene other places are hidden and the estimate
// starts from other neighbours. Each such place jumped between the measured
// light, a picture up to 750 ms old and the estimate.
// On: each eye remembers the light of every place it drew, as the ratio
// between finished colour and plain material, with how surely the game
// showed it. A place that was measured keeps that light when it is hidden,
// and lets go of it over seconds. An estimate glides instead of jumping.
// Off: every scene is estimated afresh, as before.
inline LiveSwitch lightMemory{"light-memory",false};
// The lamps, the sun with its shadow maps and the sky are read from the game,
// and the light of a place its camera does not see is worked out from them.
// Off: that light is guessed from the nearest places the camera does see
// (TrueLight.hlsli).
inline LiveSwitch trueLight{"true-light"};
// The same deferred normal program can belong to a simple indexed
// surface or to a set of instances. Reject ambiguous matches in both.
inline LiveSwitch ordinaryNormals{"ordinary-normals"};
// Layered solid materials can place a second tangent or mask texture
// beyond t2. Keep the same budget and the same verification as the
// first three slots. The narrower path is retained for comparisons.
inline LiveSwitch layeredNormals{"layered-normals"};
// Only with true-light. On: where our sum of lamps and sun does not explain the
// light the game shows, the difference is carried to hidden places nearby.
// Off: it is missing there (dark patches on far buildings, whose lamps the game
// keeps in blocks of baked light).
inline LiveSwitch lightRest{"light-rest"};
// The game's picture reaches the eyes through a filter that is equally sharp
// at every position. Off: bilinear filtering, which sharpens and blurs fine
// texture in turn as the head moves (SteadyPicture.hlsli).
inline LiveSwitch steadyPicture{"steady-picture",false};
// The game smooths its outlines. The first pixel of the ground beside a figure
// already has some of his colour, but the depth of the ground, and lay on the
// ground as a dashed outline of him wherever the eye sees past him.
// On: the clean pixels next to it stand in for it (MixedPixels.hlsli).
// Off: it counts as ground, as before.
inline LiveSwitch cleanEdges{"clean-edges"};
// Remembered sky is kept without the colour curve the game lays over a finished
// picture, and gets the curve of the present scene when it is drawn. That curve
// is fitted to each scene. Under a gate only a small piece of sky is bright, the
// upper end of the fit rests on a few samples, and with every scene all the
// remembered sky changed its brightness, by up to 11 of 255 steps.
// On: the curve follows the fits within about a second. What the game shows
// itself is exact with any curve, it is taken off and laid on again.
// Off: every scene has a curve of its own, as before.
inline LiveSwitch steadyCurve{"steady-curve"};
// Measure the optical spread of this game's final picture and put
// that glow around bright objects at their positions in each eye.
inline LiveSwitch eyeBloom{"eye-bloom"};
// Separate desktop edge smoothing when both the picture and the
// individual pixel show colour leaking across a depth step.
inline LiveSwitch unmixEdges{"unmix-edges"};
inline LiveSwitch ownEdges{"own-edges"};
// On: what the game's picture does not show is estimated once per scene, for
// every second pixel in each direction, and all pairs of that scene read it. The
// estimate is a smooth ratio, every pixel keeps its own texture. Only where no
// neighbour of the same surface has one does a pixel make its own.
// Off: every pixel of every pair makes the whole estimate, as before.
inline LiveSwitch halfEstimates{"half-estimates"};
// Only the estimated part of an unobserved surface's illumination may
// use the matching estimate of the previous scene. Each eye keeps its
// own. Current lamps, shadow maps and material are always sampled fresh.
inline LiveSwitch surfaceGuide{"surface-guide"};
// Only with half-estimates. On: the estimates of a scene last as long as the scene.
// Every pixel finds its place in them by its depth, so they stay right while the
// eye moves on, and only a place they do not hold is worked out by the pixel.
// Off: they are made again after two degrees or three centimetres, which a running
// character passes in nearly every pair.
inline LiveSwitch lastingEstimates{"lasting-estimates"};
// On: large shadow maps of the sun reach the eyes at half their width and height,
// a third of the memory and of the copying (ShadowDepth.hlsl). Off: whole.
inline LiveSwitch halfShadow{"half-shadow"};
// Align the reduced atlas to the sun's stationary texel grid. The matching
// sample offset travels with the atlas projection in the same scene.
inline LiveSwitch steadyShadows{"steady-shadows"};
// On: beyond 140 m hidden places get the light of their neighbours, as before
// true-light (TrueLight.hlsli). Off: the sum of lamps and sun at any distance.
inline LiveSwitch nearLight{"near-light"};
// On: where the game's four texels around a pixel all lie on its surface, the card
// filters them in one read. Off: eight reads for every pixel. The same picture but
// for rounding, and for pixels up to 1.14 texels wide, which are filtered as one.
inline LiveSwitch wholeSamples{"whole-samples"};
// On: the texture inside one of the game's texels is averaged from eight reads.
// Off: from twelve.
inline LiveSwitch fewerFineReads{"fewer-fine-reads"};
// Rig only. Off: paints where the light of each place comes from.
inline LiveSwitch plainLight{"plain-light"};
} // namespace vr::switches
