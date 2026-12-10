/* SPDX-License-Identifier: GPL-3.0-or-later
 * Optical read-delay/read-ahead policy moved unchanged from di.c. The
 * maintained device documents its Dolphin DVDInterface provenance there.
 * Shared by native and reference consumers; all time is guest core cycles.
 */
#include "gc_wii/di_read_timing.h"
#include <math.h>
#define GCN_DI_CORE_CLOCK_HZ ((uint64_t)di->core_clock)
#define GCN_DI_READ_COMMAND_LATENCY_US 600ull
#define GCN_DI_DVD_SECTOR_SIZE        0x800ull
#define GCN_DI_DVD_ECC_BLOCK_SIZE     (16ull * GCN_DI_DVD_SECTOR_SIZE)
#define GCN_DI_STREAMING_BUFFER_SIZE  (1024ull * 1024ull)
#define GCN_DI_BUFFER_TRANSFER_RATE   (32ull * 1024ull * 1024ull)
#define GCN_DI_BUFFER_BACK_SEEK_LIMIT (GCN_DI_DVD_ECC_BLOCK_SIZE * 2ull)

static uint64_t di_align_down_u64(uint64_t v, uint64_t align) {
    return v - (v % align);
}

static uint64_t di_align_up_u64(uint64_t v, uint64_t align) {
    uint64_t rem = v % align;
    return rem ? v + (align - rem) : v;
}

static double di_disc_physical_position(uint64_t offset) {
    const double wii_layer_size = 0x118240000ull;
    const double inner_radius = 0.024;
    const double wii_outer_radius = 0.058;
    const uint64_t two_layers = 0x118240000ull * 2ull;

    offset %= two_layers;
    if (offset > 0x118240000ull)
        offset = two_layers - offset;

    return sqrt((double)offset / wii_layer_size *
                    (wii_outer_radius * wii_outer_radius - inner_radius * inner_radius) +
                inner_radius * inner_radius);
}

static double di_seek_time(uint64_t offset_from, uint64_t offset_to) {
    const double short_seek_max_distance = 0.001;
    const double short_seek_constant = 0.035;
    const double short_seek_velocity_inverse = 50.0;
    const double long_seek_constant = 0.075;
    const double long_seek_velocity_inverse = 4.5;

    double distance = fabs(di_disc_physical_position(offset_from) -
                           di_disc_physical_position(offset_to));
    if (distance < short_seek_max_distance)
        return distance * short_seek_velocity_inverse + short_seek_constant;
    return distance * long_seek_velocity_inverse + long_seek_constant;
}

static double di_rotational_latency(uint64_t offset, double time) {
    const double track_pitch = 0.00000074;
    const double rotations_per_second = 28.5; /* GameCube disc */
    const double target_angle = fmod(di_disc_physical_position(offset) / track_pitch, 1.0);
    const double start_angle = fmod(time * rotations_per_second, 1.0);
    const double angle_diff = fmod(target_angle + 1.0 - start_angle, 1.0);
    return angle_diff / rotations_per_second;
}

static double di_raw_disc_read_time(uint64_t offset, uint64_t length) {
    const double inner_radius = 0.024;
    const double gc_outer_radius = 0.038;
    const double inner_speed = 1024.0 * 1024.0 * 2.1;
    const double outer_speed = 1024.0 * 1024.0 * 3.325;
    double physical_offset = di_disc_physical_position(offset + length / 2ull);
    double speed = (physical_offset - inner_radius) / (gc_outer_radius - inner_radius) *
                       (outer_speed - inner_speed) +
                   inner_speed;
    if (speed < 1.0)
        speed = 1.0;
    return (double)length / speed;
}

static uint64_t di_seconds_to_cycles(const GcnDiReadTiming* di, double seconds) {
    if (seconds <= 0.0)
        return 0;
    return (uint64_t)(seconds * (double)GCN_DI_CORE_CLOCK_HZ);
}

uint64_t gcn_di_read_delay(GcnDiReadTiming* di, uint64_t offset, uint32_t length) {
    if (!di || !di->core_clock || !length) return 0;
    uint64_t current_time = di->now_cycles;
    int seek = 0;
    uint64_t head_position = 0;
    uint64_t buffer_start = 0;
    uint64_t buffer_end = 0;
    uint64_t dvd_offset = di_align_down_u64(offset, GCN_DI_DVD_ECC_BLOCK_SIZE);
    const uint64_t first_block = dvd_offset;
    uint64_t ticks_until_completion = GCN_DI_READ_COMMAND_LATENCY_US * (GCN_DI_CORE_CLOCK_HZ / 1000000ull);

    if (di->read_buffer_start_time != di->read_buffer_end_time) {
        buffer_start = di->read_buffer_end_offset > GCN_DI_STREAMING_BUFFER_SIZE ?
                           di->read_buffer_end_offset - GCN_DI_STREAMING_BUFFER_SIZE :
                           0;

        if (current_time >= di->read_buffer_end_time) {
            buffer_end = di->read_buffer_end_offset;
        } else {
            uint64_t elapsed = current_time > di->read_buffer_start_time ?
                              current_time - di->read_buffer_start_time :
                              0;
            uint64_t duration = di->read_buffer_end_time - di->read_buffer_start_time;
            uint64_t span = di->read_buffer_end_offset - di->read_buffer_start_offset;
            uint64_t available = duration ? (elapsed * span / duration) : 0;
            buffer_end = di->read_buffer_start_offset +
                         di_align_down_u64(available, GCN_DI_DVD_ECC_BLOCK_SIZE);
        }
        head_position = buffer_end;
        if (dvd_offset < buffer_start)
            buffer_start = buffer_end = 0;
    }

    do {
        uint64_t next_boundary = di_align_up_u64(offset + 1ull, GCN_DI_DVD_ECC_BLOCK_SIZE);
        uint32_t chunk_length = (uint32_t)(next_boundary - offset);
        if (chunk_length > length)
            chunk_length = length;

        if (dvd_offset >= buffer_start && dvd_offset < buffer_end) {
            ticks_until_completion +=
                (uint64_t)chunk_length * GCN_DI_CORE_CLOCK_HZ / GCN_DI_BUFFER_TRANSFER_RATE;
        } else {
            if (dvd_offset != head_position) {
                seek = 1;
                ticks_until_completion += di_seconds_to_cycles(di, di_seek_time(head_position, dvd_offset));
                {
                    double time_after_seek =
                        (double)(current_time + ticks_until_completion) /
                        (double)GCN_DI_CORE_CLOCK_HZ;
                    ticks_until_completion +=
                        di_seconds_to_cycles(di, di_rotational_latency(dvd_offset, time_after_seek));
                }
            } else {
                ticks_until_completion +=
                    di_seconds_to_cycles(di, di_raw_disc_read_time(dvd_offset,
                                                               GCN_DI_DVD_ECC_BLOCK_SIZE));
            }
            head_position = dvd_offset + GCN_DI_DVD_ECC_BLOCK_SIZE;
        }

        offset += chunk_length;
        length -= chunk_length;
        dvd_offset += GCN_DI_DVD_ECC_BLOCK_SIZE;
    } while (length > 0);

    {
        const uint64_t last_block = dvd_offset;
        if (!(last_block - buffer_start <= GCN_DI_BUFFER_BACK_SEEK_LIMIT &&
              buffer_start != buffer_end)) {
            if (last_block >= buffer_end)
                di->read_buffer_start_offset = last_block;
            else
                di->read_buffer_start_offset = buffer_end;

            di->read_buffer_end_offset =
                last_block + GCN_DI_STREAMING_BUFFER_SIZE - GCN_DI_BUFFER_BACK_SEEK_LIMIT;
            if (seek) {
                uint64_t min_end = first_block + GCN_DI_STREAMING_BUFFER_SIZE;
                if (di->read_buffer_end_offset < min_end)
                    di->read_buffer_end_offset = min_end;
            }

            di->read_buffer_start_time = current_time + ticks_until_completion;
            di->read_buffer_end_time =
                di->read_buffer_start_time +
                di_seconds_to_cycles(di, di_raw_disc_read_time(
                    di->read_buffer_start_offset,
                    di->read_buffer_end_offset - di->read_buffer_start_offset));
        }
    }

    return ticks_until_completion ? ticks_until_completion : 1;
}

