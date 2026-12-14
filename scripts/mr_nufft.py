"""Gridded non-uniform FFT for the brain MRI driver's radial encodings (numpy only).

A radial sample is the Fourier sum s(k) = sum_j x_j exp(-2 pi i k . r_j) over an image on a
uniform grid r_j. Summed directly it costs (samples x voxels): n^6 for a 3D radial acquisition of
an n^3 grid. The gridded NUFFT (Dutt and Rokhlin; Fessler and Sutton; Beatty et al. 2005) computes
the same sums to a chosen accuracy in about (sigma n)^D log n + samples x W^D:

1. divide the image by the Fourier transform of the interpolation kernel (deapodization),
2. zero-pad it to sigma times its size and take one FFT,
3. interpolate every sample from the W^D grid points nearest it with a Kaiser-Bessel kernel.

`adjoint` runs the same steps transposed (spread, inverse FFT, deapodize), so it is the exact
adjoint of `forward` and conjugate gradients on forward^H forward stay consistent. With W = 8 and
sigma = 2 (the defaults) both match the direct sums to about 3e-8 of the largest sample. This is
a numerical method for the comparison pipeline, not a physics model: the direct sums remain the
reference, and the driver re-checks the NUFFT against them on every run.
"""
from __future__ import annotations

from typing import Sequence

import numpy as np

DEFAULT_WIDTH = 8
DEFAULT_OVERSAMPLING = 2.0
# Samples x kernel points handled per vectorised chunk (bounds the index/weight arrays to ~100 MB).
_CHUNK_ENTRIES = 1 << 22


def kaiser_bessel_beta(width: int, oversampling: float) -> float:
    """Beatty et al. (2005) shape parameter for a kernel of `width` grid points at `oversampling`."""
    return float(np.pi * np.sqrt((width / oversampling) ** 2 * (oversampling - 0.5) ** 2 - 0.8))


def kaiser_bessel_transform(xi: np.ndarray, width: int, beta: float) -> np.ndarray:
    """Continuous Fourier transform of I0(beta sqrt(1 - (2t/W)^2)) on |t| <= W/2, at frequency xi."""
    z = np.sqrt((beta ** 2 - (np.pi * width * np.asarray(xi, dtype=float)) ** 2).astype(complex))
    return (width * np.sinh(z) / z).real


class RadialNufft:
    """Forward and adjoint Fourier sums between a uniform image grid and non-uniform k samples.

    `k_per_m` is [..., D] in cycles per metre; `axis_mm` is the uniform grid (spacing h) of every
    image axis; `components[a]` names the k component that image axis a pairs with ((1, 0) for the
    driver's [y, x] 2D images, (0, 1, 2) for its [x, y, z] volumes)."""

    def __init__(self, k_per_m: np.ndarray, axis_mm: np.ndarray, components: Sequence[int],
                 width: int = DEFAULT_WIDTH, oversampling: float = DEFAULT_OVERSAMPLING):
        axis = np.asarray(axis_mm, dtype=float)
        if axis.ndim != 1 or axis.size < 2:
            raise ValueError("the image axis needs at least two uniform points")
        step = np.diff(axis)
        if not np.allclose(step, step[0], rtol=1e-9, atol=0.0) or step[0] <= 0:
            raise ValueError("the image axis must be uniform and increasing")
        if width < 2 or oversampling <= 1.0:
            raise ValueError("the kernel needs a width of at least 2 and oversampling above 1")
        self.shape_k = k_per_m.shape[:-1]
        self.dims = len(components)
        self.size = axis.size
        self.width = int(width)
        self.oversampling = float(oversampling)
        grid = int(np.ceil(oversampling * axis.size))
        self.grid = grid + grid % 2
        self.beta = kaiser_bessel_beta(self.width, self.oversampling)
        k = np.asarray(k_per_m, dtype=float).reshape(-1, k_per_m.shape[-1])
        self.count = k.shape[0]
        # r_j = r_c + h j' with j' = j - size // 2, so k . r_j = k . r_c + (k h) j'.
        centre = axis[self.size // 2] * 1e-3
        self.phase = np.exp(-2j * np.pi * k[:, list(components)].sum(axis=1) * centre)
        self.index = []
        self.weight = []
        offsets = np.arange(self.width)
        starts = []
        for component in components:
            t = k[:, component] * step[0] * 1e-3 * self.grid        # sample position in grid units
            first = np.floor(t - self.width / 2).astype(np.int64) + 1
            points = first[:, None] + offsets[None, :]
            arg = 2.0 * (t[:, None] - points) / self.width
            inside = np.abs(arg) <= 1.0
            values = np.i0(self.beta * np.sqrt(np.clip(1.0 - arg ** 2, 0.0, None)))
            starts.append(first)
            self.index.append(points)
            self.weight.append(np.where(inside, values, 0.0))
        # Samples are visited in order of their first-axis grid point, so each chunk touches a thin
        # slab of the grid. Along that axis the points stay unwrapped (shifted by `self.shift` to
        # be non-negative) in an extended axis of `self.extended` rows, folded modulo the grid
        # afterwards; the other axes wrap at once.
        self.order = np.argsort(starts[0], kind="stable")
        low = int(starts[0].min()) if self.count else 0
        self.shift = -low
        self.extended = (int(starts[0].max()) + self.width + self.shift) if self.count else 1
        self.index = [points[self.order] for points in self.index]
        self.weight = [values[self.order] for values in self.weight]
        self.index[0] = self.index[0] + self.shift
        for axis in range(1, self.dims):
            self.index[axis] = self.index[axis] % self.grid
        self.centred = np.arange(self.size) - self.size // 2
        self.deapodization = kaiser_bessel_transform(self.centred / self.grid, self.width, self.beta)

    def _rows(self) -> np.ndarray:
        """Grid row of every extended first-axis row."""
        return (np.arange(self.extended) - self.shift) % self.grid

    def _chunks(self):
        """(sorted sample slice, linear indices into the extended grid, kernel weights) per chunk."""
        step = max(1, _CHUNK_ENTRIES // self.width ** self.dims)
        for start in range(0, self.count, step):
            part = slice(start, min(self.count, start + step))
            linear = np.zeros((part.stop - part.start,) + (1,) * self.dims, dtype=np.int64)
            weight = np.ones_like(linear, dtype=float)
            for axis in range(self.dims):
                shape = [part.stop - part.start] + [1] * self.dims
                shape[axis + 1] = self.width
                linear = linear * self.grid + self.index[axis][part].reshape(shape)
                weight = weight * self.weight[axis][part].reshape(shape)
            yield part, linear.reshape(len(linear), -1), weight.reshape(len(weight), -1)

    def _deapodize(self, image: np.ndarray) -> np.ndarray:
        for axis in range(self.dims):
            shape = [1] * self.dims
            shape[axis] = -1
            image = image / self.deapodization.reshape(shape)
        return image

    def _embed(self):
        return np.ix_(*([self.centred % self.grid] * self.dims))

    def forward(self, image: np.ndarray) -> np.ndarray:
        """s_k = sum_j image_j exp(-2 pi i k . r_j), shaped like the k samples."""
        if image.shape != (self.size,) * self.dims:
            raise ValueError(f"image must be {(self.size,) * self.dims}, got {image.shape}")
        padded = np.zeros((self.grid,) * self.dims, dtype=complex)
        padded[self._embed()] = self._deapodize(image.astype(complex))
        spectrum = np.take(np.fft.fftn(padded), self._rows(), axis=0).ravel()
        out = np.empty(self.count, dtype=complex)
        for part, linear, weight in self._chunks():
            out[self.order[part]] = np.sum(spectrum[linear] * weight, axis=1)
        return (out * self.phase).reshape(self.shape_k)

    def adjoint(self, samples: np.ndarray) -> np.ndarray:
        """image_j = sum_k samples_k exp(+2 pi i k . r_j): the exact adjoint of `forward`."""
        values = np.asarray(samples, dtype=complex).reshape(-1)
        if values.size != self.count:
            raise ValueError(f"expected {self.count} samples, got {values.size}")
        values = (values * self.phase.conj())[self.order]
        cells = self.grid ** self.dims
        slab = cells // self.grid
        real = np.zeros(self.extended * slab)
        imag = np.zeros(self.extended * slab)
        for part, linear, weight in self._chunks():
            spread = weight * values[part, None]
            low, high = int(linear.min()), int(linear.max()) + 1
            local = (linear - low).ravel()
            real[low:high] += np.bincount(local, spread.real.ravel(), minlength=high - low)
            imag[low:high] += np.bincount(local, spread.imag.ravel(), minlength=high - low)
        extended = (real + 1j * imag).reshape((self.extended,) + (self.grid,) * (self.dims - 1))
        grid = np.zeros((self.grid,) * self.dims, dtype=complex)
        for row, target in enumerate(self._rows()):
            grid[target] += extended[row]
        image = np.fft.ifftn(grid) * cells
        return self._deapodize(image[self._embed()])
