/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_CORE_GRID_RAY_H
#define SWAT3_CORE_GRID_RAY_H

#include <float.h>
#include <math.h>
#include <stddef.h>

static inline void swat3_grid_focus_range(double *samples, size_t n,
                                          double raw_min, double raw_max,
                                          double *out_origin, double *out_span)
{
  *out_origin = raw_min;
  *out_span = raw_max - raw_min;
  if (n < 64u || !(raw_max > raw_min))
    return;

  for (size_t gap = n / 2u; gap > 0u; gap /= 2u) {
    for (size_t i = gap; i < n; i++) {
      const double sample = samples[i];
      size_t j = i;
      while (j >= gap && samples[j - gap] > sample) {
        samples[j] = samples[j - gap];
        j -= gap;
      }
      samples[j] = sample;
    }
  }

  const double p2 = samples[(n * 2u) / 100u];
  const double p98 = samples[(n * 98u) / 100u];
  const double core = p98 - p2;
  if (core > 1.0 && (raw_max - raw_min) > 2.5 * core) {
    double pad = core * 0.10;
    if (pad < 64.0) pad = 64.0;
    double lo = p2 - pad;
    if (lo < raw_min) lo = raw_min;
    double hi = p98 + pad;
    if (hi > raw_max) hi = raw_max;
    if (hi > lo) {
      *out_origin = lo;
      *out_span = hi - lo;
    }
  }
}

struct swat3_grid_rect {
  int x0, x1, z0, z1;
};

struct swat3_grid_ray_axis {
  double front, delta, width, t_max;
  int cell, end, lower, upper, mirror;
};

struct swat3_grid_ray {
  struct swat3_grid_ray_axis x, z;
};

static inline int grid_ray_cell(const struct swat3_grid_ray_axis *axis, double p)
{
  if (p <= axis->lower) return axis->lower;
  if (p >= axis->upper) return axis->upper;
  return (int)p;
}

static inline void grid_ray_crossing(struct swat3_grid_ray_axis *axis)
{
  /* Recompute t_max from the next boundary to avoid accumulated error. */
  axis->t_max = axis->cell < axis->end
              ? (axis->cell + 1 - axis->front) / axis->delta : INFINITY;
}

static inline struct swat3_grid_ray_axis grid_ray_axis(double a, double b,
                                                      double pad, int side,
                                                      int lower, int upper)
{
  struct swat3_grid_ray_axis axis = { .lower = lower, .upper = upper, .mirror = -1 };
  if (b < a) {
    /* Reflect the axis so the leading edge always crosses increasing cells. */
    axis.mirror = side - 1;
    axis.lower = axis.mirror - upper;
    axis.upper = axis.mirror - lower;
    a = side - a;
    b = side - b;
  }
  /* Keep boundaries closed through the grid transform and crossing arithmetic. */
  pad += 64.0 * DBL_EPSILON * (fabs(a) + fabs(b) + side);
  axis.front = a + pad;
  axis.delta = b - a;
  axis.width = 2.0 * pad;
  axis.cell = grid_ray_cell(&axis, axis.front);
  axis.end = grid_ray_cell(&axis, b + pad);
  grid_ray_crossing(&axis);
  return axis;
}

static inline int grid_ray_back(const struct swat3_grid_ray_axis *axis, double t)
{
  const int cell = grid_ray_cell(axis, axis->front - axis->width + t * axis->delta);
  return cell < axis->cell ? cell : axis->cell;
}

static inline struct swat3_grid_rect grid_ray_rect(const struct swat3_grid_ray *ray,
                                                   int x0, int z0)
{
  struct swat3_grid_rect rect = { x0, ray->x.cell, z0, ray->z.cell };
  if (ray->x.mirror >= 0) {
    rect.x0 = ray->x.mirror - ray->x.cell;
    rect.x1 = ray->x.mirror - x0;
  }
  if (ray->z.mirror >= 0) {
    rect.z0 = ray->z.mirror - ray->z.cell;
    rect.z1 = ray->z.mirror - z0;
  }
  return rect;
}

static inline struct swat3_grid_rect grid_ray_first(const struct swat3_grid_ray *ray)
{
  return grid_ray_rect(ray, grid_ray_back(&ray->x, 0.0), grid_ray_back(&ray->z, 0.0));
}

/* Amanatides–Woo traversal of the leading corner of the padded segment.
 * Each crossing adds a column or row back to the trailing edge. At a tie,
 * the first strip covers one side neighbor and the second covers the other
 * side neighbor and the diagonal cell. Padding also covers rays on grid lines. */
static inline int grid_ray_next(struct swat3_grid_ray *ray, struct swat3_grid_rect *rect)
{
  if (ray->x.cell == ray->x.end && ray->z.cell == ray->z.end)
    return 0;
  if (ray->x.t_max <= ray->z.t_max) {
    ++ray->x.cell;
    *rect = grid_ray_rect(ray, ray->x.cell, grid_ray_back(&ray->z, ray->x.t_max));
    grid_ray_crossing(&ray->x);
  } else {
    ++ray->z.cell;
    *rect = grid_ray_rect(ray, grid_ray_back(&ray->x, ray->z.t_max), ray->z.cell);
    grid_ray_crossing(&ray->z);
  }
  return 1;
}

#endif
