# Magnetic resonance imaging: how the brain image is acquired

[Scenario documentation](README.md) · [Documentation index](../README.md)

The brain phantom ([scenario](../../examples/scenarios/testscenario_magnetic_resonance_brain/testscenario_magnetic_resonance_brain.js),
[driver](../../scripts/run_magnetic_resonance_brain.py)) produces a proton-density MRI of a
procedural head. Each tissue's brightness is the ¹H (proton) number density that Geant4 computes
for that tissue's material. This page explains how the driver turns those densities into k-space
and back into an image, and what the validation checks on the result.

## What comes from where

| Part | Source |
| --- | --- |
| Which tissue sits where | A procedural, BrainWeb-inspired digital phantom (the driver draws it). |
| How bright each tissue is | Geant4: the scenario reports each tissue material's ¹H number density in `material_probes`. |
| How the scanner encodes position | A declared acquisition protocol (`PROTOCOL` in the driver): gradients, timing, a uniform readout decay and receiver noise. |
| How the image is formed | An inverse FFT of the acquired k-space. |

The acquisition and reconstruction are signal processing. They are not engine physics, and
Geant4 does not simulate nuclear spin. The protocol's readout decay is a single apparatus value
for every voxel (field inhomogeneity), so it blurs the image slightly but adds no tissue contrast.
T1/T2 weighting is not implemented.

## Spin-warp acquisition

Since 2026-11-28 the driver acquires k-space the way a 2D Fourier (spin-warp) scanner does.
Before that, it took the FFT of the phantom image, so the "acquisition" could only reproduce
its own grid.

- **The object is finer than the scanner.** The phantom is drawn on a grid twice as fine as the
  240 × 240 image along each axis. Each scanner pixel therefore covers four object cells, and
  edges fall inside pixels as they do in a real head.
- **Readout (x).** While the receiver samples every dwell time Δt (62.5 kHz bandwidth, so
  Δt = 16 µs), a readout gradient Gx is on. A spin at position x accrues phase at the rate
  γ̄·Gx·x, where γ̄ = 42.577 MHz/T is the proton gyromagnetic ratio over 2π.
- **Phase encoding (y).** Before each readout line, a phase-encode gradient Gy is switched on for
  τ = 1 ms. Each line uses the next step of Gy, from −120 to +119 steps.
- **Each sample is an explicit sum over voxels.** For phase step n and sample time t,

  S(n, t) = Σ ρ(x, y) · exp(−2πi γ̄ (Gx·x·t + Gyₙ·y·τ)) · exp(−t / T2*) + noise.

  Here ρ is the proton density relative to CSF, T2* = 40 ms is the uniform readout decay, and the
  receiver noise is fixed-seed complex Gaussian noise at 0.1 % of the largest sample.
- **The gradients set the field of view.** Gx is chosen so one dwell advances k by 1/FOV, which
  gives FOV = 1 / (γ̄·Gx·Δt). For a 180 mm FOV, Gx = 8.16 mT/m. The phase-encode step is
  0.130 mT/m, and the largest phase-encode gradient is 15.7 mT/m.
- **Reconstruction** is an inverse 2D FFT on that nominal grid. Pixel j sits at
  (j − n/2)·FOV/n.
- **The volume (3D)** uses the same readout along x, phase-encodes both y and z, and is
  reconstructed with an inverse 3D FFT on a 112³ grid.

## What the validation checks

The suite case `magnetic_resonance_brain_image` grades the driver's `mr_brain_image` emit. It
checks the tissue contrast (intensity tracks proton density, r ≥ 0.95; CSF brightest; grey matter
brighter than white; skull dark; air below 0.12) and that the reconstruction is faithful to the
object at scanner resolution (r ≥ 0.9). Two checks grade the encoding itself:

- **`geometry_from_gradients`.** The driver measures the head's half-widths where the central row
  and column first rise through half the scalp level. In the reconstruction they must be within
  half a pixel (0.375 mm) of the same measurement on the object. Measured: 71.82 and 88.17 mm
  against 72.00 and 88.13 mm, an error of 0.18 mm.
- **`miscalibration_detected`.** A control acquisition runs with the gradients 3 % weak, while the
  reconstruction still assumes the nominal ones. Weaker gradients reach less k-space per sample,
  so the head reconstructs about 3 % smaller (70.29 and 85.93 mm). That 2.19 mm error must exceed
  the tolerance, which shows the geometry check would catch a scaling mistake.

The emit's `acquisition` block records the protocol, γ̄, the gradients, the readout duration
(3.84 ms), the FOV the gradients imply, the object grid, and every measured half-width.

To run it:

```sh
build/render-venv/bin/python scripts/run_magnetic_resonance_brain.py \
    --binary build/dev/trech --runs-dir build/dev
```

`tests/test_mr_brain_acquisition.py` (CTest `trech_mr_brain_acquisition`, numpy only) checks the
encoding without a Geant4 run. It checks that the gradients give the requested FOV, that a point
source reconstructs on its own pixel in 2D and 3D, and that an object on the scanner grid
acquires exactly its FFT. It also checks that 3 %-weak gradients shrink the head by 3 %.

## Radial comparison

Add `--radial-size 64` to the same command to acquire a second 2D image on an
even grid. The driver rotates the readout gradient across evenly spaced angles,
sampling each spoke through the echo at the centre of k-space. It calculates
complex samples from the oversampled phantom with a
[gridded non-uniform FFT](#gridded-non-uniform-fft). The reconstruction uses a
density-compensated adjoint, which sums the samples back onto the image grid with
weights proportional to radius away from the centre. This accounts for the wider
spacing between spokes at higher spatial frequencies. [Sampling Density Compensation in MRI](https://doi.org/10.1002/%28SICI%291522-2594%28199901%2941%3A1%3C179%3A%3AAID-MRM25%3E3.0.CO%3B2-V)

The run directory gains `mr_brain_radial.npz` with the complex samples, their
`(kx, ky)` coordinates in cycles per metre, readout times, radial weights, the
phantom and the reconstructed image. The `radial_comparison` block in
`mr_brain_image.json` reports the grid, acquisition settings and correlation
with the phantom. This is a proton-density comparison with uniform readout decay.
The usual 2D and 3D Cartesian checks still grade the spin-warp output.

The NumPy test checks an off-axis spoke against direct voxel sums, verifies that
an off-centre point reconstructs on its own pixel and rebuilds the image from the
saved radial data.

### Gridded non-uniform FFT

Each radial sample is a Fourier sum over every voxel of the object, at a k-space point that
does not lie on a grid. Until 2026-12-14 the driver computed these sums one by one, so a 3D
radial comparison cost about n⁶ operations and grids beyond 48³ were impractical. It now uses a
*gridded non-uniform FFT* (NUFFT), the standard fast method for non-Cartesian MRI, in
[`scripts/mr_nufft.py`](../../scripts/mr_nufft.py):

1. divide the image by the Fourier transform of a small interpolation kernel,
2. zero-pad it to twice its size along every axis and take one FFT,
3. interpolate each sample from the 8 nearest grid points per axis with a Kaiser–Bessel kernel.

The back-projection used by the reconstructions (the adjoint, E^H) runs the same steps
backwards and is the exact mathematical adjoint of the forward NUFFT, so the iterative
reconstruction's normal equations stay consistent. The Toeplitz kernel is one more adjoint, on
the lag grid. With an 8-point kernel and 2× padding, the NUFFT matches the direct sums to about
3 × 10⁻⁸ of the largest sample, far below the receiver noise the protocol adds (`noise_fraction`).

Every run checks this rather than assuming it. Each radial block in `mr_brain_image.json` gains
an `encoding` record with the method, kernel width and padding, and a `check` that recomputes
four spokes by direct voxel sums. It reports the largest relative error of the samples
(`encode_max_relative_error`, about 2 × 10⁻⁸) and of their back-projection
(`adjoint_max_relative_error`, about 3 × 10⁻⁷). For example:

```json
"encoding": {"method": "nufft", "kernel_width": 8, "oversampling": 2.0,
             "check": {"spokes": [0, 1206, 2413, 3619],
                       "encode_max_relative_error": 1.9e-08, "adjoint_max_relative_error": 3.6e-07}}
```

`--radial-encoding direct` restores the explicit sums, for example to reproduce an older archive
or to check a change to the NUFFT. The archives record the method as `encoding_method`. The
correlations below are the same to four decimal places with either method.

### Iterative radial reconstruction

Since 2026-12-09 both radial comparisons also reconstruct each image iteratively. An adjoint
only sums the samples back onto the grid, so the radial point-spread function stays in the
image as blur. The iterative reconstruction instead finds the image whose simulated samples
best match the measured ones in the least-squares sense. It solves the normal equations
E^H E x = E^H y by conjugate gradients, where E maps an image on the scanner grid to the
sampled k-space points.

Two choices keep it fast and honest:

- **Toeplitz embedding.** On a uniform grid, E^H E depends only on the offset between two
  pixels, so it is a convolution. The driver computes that convolution kernel once, embeds it in
  a grid twice as large along every axis and applies it with two FFTs per iteration. The test
  checks that this equals the explicit E^H E on random non-uniform samples, in 2D and 3D.
- **Stopping on the noise level (the discrepancy principle).** More iterations fit finer detail
  and, eventually, the receiver noise. The solver stops as soon as the remaining data mismatch
  |E x − y|² falls to the noise energy the protocol declares (`noise_fraction` × the peak sample
  per component, 2σ² per complex sample). The phantom is never consulted.

The `radial_comparison` and `radial_comparison_3d` blocks gain an `iterative` record
(`iterations`, `stopped_by`, `residual_to_noise`, `phantom_corr`), and the archives gain
`iterative_reconstruction`. The adjoint image stays the archived `reconstruction`. With the
Geant4-derived proton densities, the 2D 64² image improves from r = 0.933 to 0.985 after 8
iterations.

### 3D radial comparison

Add `--radial-3d-size 24` to acquire the volumetric phantom along 3D radial spokes, often
called a *kooshball* trajectory because the spokes radiate from the centre of k-space in every
direction. Each spoke passes through the echo at the centre of k-space, like the 2D spokes.
Spoke directions spread evenly over a hemisphere on a golden-angle spiral, and every full spoke
also samples the opposite direction. The driver uses ⌈π n²/2⌉ spokes, so neighbouring spokes
lie at most one k-space step apart at the edge of k-space (the Nyquist radius). For n = 24 that
is 905 spokes of 25 samples. Samples crowd together near the centre as 1/r², so the
density-compensated adjoint weights each sample by r². The centre sample, which every spoke
shares, gets 1/12, the integral of r² over the central interval.

The run directory gains `mr_brain_radial_3d.npz` with the complex samples, their
`(kx, ky, kz)` coordinates, readout times, weights, the phantom at scanner resolution, the
radial reconstruction and the Cartesian reconstruction of the same object on the same grid.
The `radial_comparison_3d` block in `mr_brain_image.json` reports both correlations with the
phantom. With the Geant4-derived proton densities (2026-12-14, adjoint and
[iterative](#iterative-radial-reconstruction) reconstructions of the same samples, encoded with
the [NUFFT](#gridded-non-uniform-fft); time is for the whole comparison on one Apple-silicon
core, the direct sums' time in brackets where it was measured):

| Grid | Spokes | Radial samples | Adjoint r | Iterative r (iterations) | Cartesian r | Time |
| --- | --- | --- | --- | --- | --- | --- |
| 16³ | 403 | 6,851 | 0.967 | 0.982 (18) | 0.976 | 0.2 s (0.3 s) |
| 24³ | 905 | 22,625 | 0.958 | 0.968 (17) | 0.973 | 0.6 s (1.2 s) |
| 48³ | 3,620 | 177,380 | 0.952 | 0.979 (21) | 0.986 | 4.4 s (about 25 s) |
| 64³ | 6,434 | 418,210 | 0.945 | 0.975 (20) | 0.987 | 11 s |
| 96³ | 14,477 | 1,404,269 | 0.915 | 0.971 (21) | 0.988 | 42 s, 4 GB peak memory |

The adjoint trails the Cartesian inverse FFT and the gap widens with the grid, because it leaves
the blur of the radial point-spread function in place. The iterative reconstruction removes most
of that blur: it beats the Cartesian image at 16³ and closes most of the gap at 24³ and above,
but a gap of about 0.012–0.017 remains from 48³ to 96³. Larger grids became practical with the
NUFFT: the run time now grows roughly as the number of samples (n³) times the kernel's 8³
points, plus FFTs of twice the grid. The test checks
that the spokes meet the Nyquist spacing, that an off-axis sample equals its voxel sum (with
both methods), that an off-centre point reconstructs on its own voxel, that the archive replays
both reconstructions, and that the NUFFT matches the direct sums on off-grid samples in 2D and 3D
and is the exact adjoint of itself.

## Remaining work

The README brain GIF and the catalog thumbnail were rendered with the earlier FFT-of-phantom
acquisition; recapturing them is a gated media task. T1/T2-weighted sequences (they need a
Geant4-anchored relaxation proxy), real BrainWeb ingestion, the remaining 3D gap to the
Cartesian image, grids beyond 96³ (memory) and other non-Cartesian trajectories (spirals,
stack-of-stars) are queued in the
[resonance roadmap](../../AGENTS/scenarios/resonance/ROADMAP.md#priority-queue).
