#!/usr/bin/env python3
"""The brain MRI driver's spin-warp acquisition encodes space through its gradients.

scripts/run_magnetic_resonance_brain.py acquires k-space as explicit voxel sums under a readout
gradient and stepped phase-encode gradients, then reconstructs with an inverse FFT on the grid
the protocol implies. These checks need only numpy (no Geant4 run):

- the protocol's gradients and dwell give the requested FOV (gamma_bar Gx dwell FOV = 1);
- a point source reconstructs on its own pixel, in 2D and 3D, at any position;
- with no decay or noise, an object on the scanner grid acquires exactly its 2D FFT;
- gradients 3% weak shrink the reconstructed geometry by 3%;
- block_mean and scanner_axis put each scanner pixel at the centre of its oversampled cells;
- 2D and 3D radial spokes are direct voxel sums, their density-compensated adjoints register an
  off-centre point, and each comparison archive replays its reconstruction exactly;
- the Toeplitz embedding applies E^H E exactly (2D and 3D), and the conjugate-gradient
  reconstruction stops by the discrepancy principle and beats the density-compensated adjoint.
"""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import run_magnetic_resonance_brain as mr  # noqa: E402

QUIET = dict(mr.PROTOCOL, noise_fraction=0.0, readout_decay_ms=1e12)


class AcquisitionTests(unittest.TestCase):
    def test_fov_from_gradients(self):
        enc = mr.encoding(240, 180.0)
        fov = 1.0 / (mr.GAMMA_BAR_HZ_PER_T * enc["gx_t_per_m"] * enc["dwell_s"])
        self.assertAlmostEqual(fov * 1e3, 180.0, places=9)
        fov_pe = 1.0 / (mr.GAMMA_BAR_HZ_PER_T * enc["phase_step_t_per_m"] * enc["tau_s"])
        self.assertAlmostEqual(fov_pe * 1e3, 180.0, places=9)
        # A realistic clinical readout gradient (mT/m) for 62.5 kHz over 180 mm.
        self.assertTrue(5.0 < enc["gx_t_per_m"] * 1e3 < 15.0)

    def test_point_source_lands_on_its_pixel(self):
        n, fov = 32, 64.0
        for (iy, ix) in ((16, 16), (3, 27), (30, 1)):
            rho = np.zeros((n, n))
            rho[iy, ix] = 1.0
            recon = mr.reconstruct(mr.acquire(rho, fov, n, QUIET))
            self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (iy, ix))
        rho3 = np.zeros((16, 16, 16))
        rho3[4, 11, 7] = 1.0
        recon3 = mr.reconstruct(mr.acquire(rho3, 32.0, 16, QUIET))
        self.assertEqual(np.unravel_index(recon3.argmax(), recon3.shape), (4, 11, 7))

    def test_on_grid_object_acquires_its_fft(self):
        n = 24
        rng = np.random.default_rng(3)
        rho = rng.random((n, n))
        k = mr.acquire(rho, 48.0, n, QUIET)
        # Scanner pixel j sits at (j - n/2) * fov/n and k index p at (p - n/2) / fov.
        reference = np.fft.fftshift(np.fft.fft2(np.fft.ifftshift(rho)))
        self.assertLess(np.abs(k - reference).max(), 1e-9 * np.abs(reference).max())

    def test_miscalibrated_gradients_rescale_geometry(self):
        n, fov, over = 120, 180.0, 2
        axis = mr.scanner_axis(n, fov)
        fine = mr.build_phantom(n, fov, axis=mr.scanner_axis(n, fov, over))
        rho = (fine != mr.LAB["air"]).astype(float)
        level = 0.5
        nominal = mr.head_semi_axes(mr.reconstruct(mr.acquire(rho, fov, n, QUIET)), axis, level)
        weak = mr.head_semi_axes(
            mr.reconstruct(mr.acquire(rho, fov, n, QUIET, gradient_scale=0.97)), axis, level)
        for a, truth in (("x", 72.0), ("y", 88.0)):
            self.assertLess(abs(nominal[a] - truth), 0.5 * fov / n)
            # Weak gradients reach less k-space per sample: the object reconstructs smaller.
            self.assertAlmostEqual(weak[a] / nominal[a], 0.97, delta=0.004)

    def test_grids_are_centred(self):
        axis = mr.scanner_axis(8, 16.0)
        self.assertEqual(list(axis), [-8.0, -6.0, -4.0, -2.0, 0.0, 2.0, 4.0, 6.0])
        fine = mr.scanner_axis(8, 16.0, 4)
        np.testing.assert_allclose(fine.reshape(8, 4).mean(axis=1), axis)
        block = mr.block_mean(np.arange(16.0).reshape(4, 4), 2)
        np.testing.assert_allclose(block, [[2.5, 4.5], [10.5, 12.5]])

    def test_radial_spokes_match_direct_voxel_sums(self):
        n, fov = 16, 48.0
        axis = mr.scanner_axis(n, fov)
        kxy, weights, times, gradient = mr.radial_encoding(n, fov, QUIET)
        centre = n // 2
        self.assertAlmostEqual(mr.GAMMA_BAR_HZ_PER_T * gradient / QUIET["readout_bandwidth_hz"]
                               * fov * 1e-3, 1.0)
        np.testing.assert_array_equal(kxy[:, centre], 0.0)
        self.assertGreater(weights[centre], 0)
        self.assertLess(weights[centre], weights[centre + 1])
        self.assertGreater(abs(kxy[1, 0, 0] * kxy[1, 0, 1]), 0)
        rho = np.arange(n * n, dtype=float).reshape(n, n) / (n * n)
        signal = mr.acquire_radial(rho, axis, kxy, times, QUIET)
        kx, ky = kxy[1, 3]
        expected = np.sum(rho * np.exp(-2j * np.pi * 1e-3 * (kx * axis[None, :] + ky * axis[:, None])))
        np.testing.assert_allclose(signal[1, 3], expected, atol=1e-12)
        np.testing.assert_allclose(signal[:, centre], rho.sum(), atol=1e-12)

    def test_radial_adjoint_registers_asymmetric_point_and_empty_image(self):
        n, fov = 24, 64.0
        axis = mr.scanner_axis(n, fov)
        kxy, weights, times, _ = mr.radial_encoding(n, fov, QUIET)
        rho = np.zeros((n, n))
        rho[5, 17] = 1.0
        signal = mr.acquire_radial(rho, axis, kxy, times, QUIET)
        recon = mr.reconstruct_radial(signal, kxy, weights, axis)
        self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (5, 17))
        np.testing.assert_array_equal(mr.reconstruct_radial(signal * 0, kxy, weights, axis), 0.0)

    def test_radial_protocol_refuses_invalid_grid(self):
        with self.assertRaisesRegex(ValueError, "even integer"):
            mr.radial_encoding(17, 180.)
        with self.assertRaisesRegex(ValueError, "before excitation"):
            mr.radial_encoding(628, 180.)

    def test_radial_comparison_archives_samples_and_phantom(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        with tempfile.TemporaryDirectory() as output:
            path = Path(output) / "radial.npz"
            comparison = mr.radial_comparison(64, 180.0, proton, 1.0, path)
            self.assertEqual(comparison["role"], "validation")
            self.assertGreater(comparison["recon_phantom_corr"], .90)
            with np.load(path) as arrays:
                self.assertEqual(arrays["reconstruction"].shape, (64, 64))
                self.assertEqual(arrays["samples"].shape, arrays["kxy_per_m"].shape[:-1])
                actual = mr.reconstruct_radial(arrays["samples"], arrays["kxy_per_m"],
                                                arrays["radial_weights"], arrays["axis_mm"])
                np.testing.assert_array_equal(arrays["reconstruction"], actual)
                iterative, _ = mr.reconstruct_radial_iterative(
                    arrays["samples"], arrays["kxy_per_m"], arrays["axis_mm"],
                    mr.radial_noise_sigma(arrays["samples"]))
                np.testing.assert_array_equal(arrays["iterative_reconstruction"], iterative)
            solve = comparison["iterative"]
            self.assertEqual(solve["stopped_by"], "discrepancy")
            self.assertGreater(solve["phantom_corr"], comparison["recon_phantom_corr"] + 0.03)

    def test_toeplitz_embedding_applies_the_normal_operator_exactly(self):
        rng = np.random.default_rng(11)
        for dims, n in ((2, 8), (3, 6)):
            fov = 30.0
            axis = mr.scanner_axis(n, fov)
            k = rng.normal(scale=40.0, size=(5, 7, dims))          # arbitrary non-uniform samples
            x = rng.normal(size=(n,) * dims) + 1j * rng.normal(size=(n,) * dims)
            e = [mr.encoding_matrix(k[..., d].ravel(), axis) for d in range(dims)]
            if dims == 2:     # [y, x] image
                forward = np.einsum("sy,sx,yx->s", e[1], e[0], x)
            else:             # [x, y, z] image
                forward = np.einsum("sx,sy,sz,xyz->s", e[0], e[1], e[2], x)
            want = mr.radial_normal_adjoint(forward.reshape(k.shape[:-1]), k, axis)
            spectrum = mr.radial_toeplitz_kernel(k, axis)
            padded = np.zeros((2 * n,) * dims, dtype=complex)
            padded[(slice(0, n),) * dims] = x
            got = np.fft.ifftn(spectrum * np.fft.fftn(padded))[(slice(0, n),) * dims]
            np.testing.assert_allclose(got, want, atol=1e-9 * np.abs(want).max())

    def test_iterative_reconstruction_stops_on_noise_and_beats_the_adjoint(self):
        n, fov = 32, 180.0
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        kxy, weights, times, _ = mr.radial_encoding(n, fov)
        over = mr.PROTOCOL["object_oversample"]
        fine = mr.scanner_axis(n, fov, over)
        lab = mr.build_phantom(n, fov, axis=fine)
        rho = np.array([proton.get(mr.LAB_TISSUE[i], 0.0) for i in range(len(mr.LAB))])[lab]
        axis = mr.scanner_axis(n, fov)
        samples = mr.acquire_radial(rho, fine, kxy, times)
        truth = mr.block_mean(rho, over)
        adjoint = mr.reconstruct_radial(samples, kxy, weights, axis)
        image, record = mr.reconstruct_radial_iterative(samples, kxy, axis, mr.radial_noise_sigma(samples))
        self.assertEqual(record["stopped_by"], "discrepancy")
        self.assertLessEqual(record["residual_to_noise"], 1.0)
        self.assertLess(record["iterations"], 50)
        corr = lambda a: np.corrcoef(truth.ravel(), a.ravel())[0, 1]
        self.assertGreater(corr(image), corr(adjoint) + 0.02)
        # A point on the grid with no decay or noise: the solve registers it, and no signal gives 0.
        point = np.zeros((n, n))
        point[7, 20] = 1.0
        quiet = mr.acquire_radial(point, axis, kxy, times, QUIET)
        image, record = mr.reconstruct_radial_iterative(quiet, kxy, axis, 1e-6)
        self.assertEqual(np.unravel_index(image.argmax(), image.shape), (7, 20))
        empty, record = mr.reconstruct_radial_iterative(quiet * 0, kxy, axis, 1e-6)
        np.testing.assert_array_equal(empty, 0.0)
        self.assertEqual((record["iterations"], record["stopped_by"]), (0, "no signal"))

    def test_3d_radial_spokes_cover_the_sphere_at_nyquist(self):
        n, fov = 16, 48.0
        kxyz, weights, times, gradient = mr.radial_encoding_3d(n, fov, QUIET)
        centre = n // 2
        self.assertEqual(kxyz.shape, (int(np.ceil(np.pi * n * n / 2)), n + 1, 3))
        np.testing.assert_array_equal(kxyz[:, centre], 0.0)
        self.assertAlmostEqual(weights[centre], 1 / 12)
        np.testing.assert_allclose(weights[centre + 1:-1], np.arange(1, n // 2) ** 2)
        self.assertEqual(weights[-1], 0.5 * (n // 2) ** 2)
        edge = kxyz[:, -1] / np.linalg.norm(kxyz[:, -1], axis=1)[:, None]
        self.assertTrue(np.all(edge[:, 2] > 0), "one hemisphere; full spokes cover the other")
        both = np.vstack([edge, -edge])
        cosine = edge @ both.T
        cosine[np.arange(len(edge)), np.arange(len(edge))] = -2.0
        gap = np.arccos(np.clip(cosine.max(axis=1), -1.0, 1.0)) * n / 2
        self.assertLessEqual(gap.max(), 1.0, "neighbouring spokes within one step at k_max")
        k_step = mr.GAMMA_BAR_HZ_PER_T * gradient / QUIET["readout_bandwidth_hz"]
        np.testing.assert_allclose(np.linalg.norm(kxyz[:, -1], axis=1), k_step * n / 2)

    def test_3d_radial_samples_match_direct_voxel_sums(self):
        n, fov = 8, 40.0
        axis = mr.scanner_axis(n, fov)
        kxyz, _, times, _ = mr.radial_encoding_3d(n, fov, QUIET)
        rho = np.random.default_rng(3).random((n, n, n))
        signal = mr.acquire_radial_3d(rho, axis, kxyz, times, QUIET)
        kx, ky, kz = kxyz[17, 2]
        X, Y, Z = np.meshgrid(axis, axis, axis, indexing="ij")
        expected = np.sum(rho * np.exp(-2j * np.pi * 1e-3 * (kx * X + ky * Y + kz * Z)))
        np.testing.assert_allclose(signal[17, 2], expected, atol=1e-10)
        np.testing.assert_allclose(signal[:, n // 2], rho.sum(), atol=1e-10)

    def test_3d_radial_adjoint_registers_asymmetric_point(self):
        n, fov = 16, 64.0
        axis = mr.scanner_axis(n, fov)
        kxyz, weights, times, _ = mr.radial_encoding_3d(n, fov, QUIET)
        rho = np.zeros((n, n, n))
        rho[3, 11, 6] = 1.0
        signal = mr.acquire_radial_3d(rho, axis, kxyz, times, QUIET)
        recon = mr.reconstruct_radial_3d(signal, kxyz, weights, axis)
        self.assertEqual(np.unravel_index(recon.argmax(), recon.shape), (3, 11, 6))
        np.testing.assert_array_equal(mr.reconstruct_radial_3d(signal * 0, kxyz, weights, axis), 0.0)
        with self.assertRaisesRegex(ValueError, "even integer"):
            mr.radial_encoding_3d(15, 180.)
        with self.assertRaisesRegex(ValueError, "before excitation"):
            mr.radial_encoding_3d(628, 180.)

    def test_3d_radial_comparison_archives_samples_and_phantom(self):
        proton = dict(csf=1., fat=.96, grey=.84, muscle=.68, white=.67, skull=.14, air=.001)
        with tempfile.TemporaryDirectory() as output:
            path = Path(output) / "radial_3d.npz"
            comparison = mr.radial_comparison_3d(16, 180.0, proton, 1.0, path)
            self.assertEqual(comparison["role"], "validation")
            self.assertGreater(comparison["recon_phantom_corr"], .94)
            self.assertGreater(comparison["cartesian_phantom_corr"], comparison["recon_phantom_corr"])
            with np.load(path) as arrays:
                self.assertEqual(arrays["reconstruction"].shape, (16, 16, 16))
                self.assertEqual(arrays["samples"].shape, arrays["kxyz_per_m"].shape[:-1])
                actual = mr.reconstruct_radial_3d(arrays["samples"], arrays["kxyz_per_m"],
                                                   arrays["radial_weights"], arrays["axis_mm"])
                np.testing.assert_array_equal(arrays["reconstruction"], actual)
                iterative, _ = mr.reconstruct_radial_iterative(
                    arrays["samples"], arrays["kxyz_per_m"], arrays["axis_mm"],
                    mr.radial_noise_sigma(arrays["samples"]))
                np.testing.assert_array_equal(arrays["iterative_reconstruction"], iterative)
            solve = comparison["iterative"]
            self.assertEqual(solve["stopped_by"], "discrepancy")
            self.assertGreater(solve["phantom_corr"], comparison["recon_phantom_corr"])


if __name__ == "__main__":
    unittest.main()
