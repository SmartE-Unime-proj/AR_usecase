# BeastTagXR Calibration

BeastTagXR maps camera-frame tag positions onto the HUD using an approximate
2D transform. The marks show the general direction of a tag. They are not
spatially registered AR.

## Mapping model

For a tag center `(camera_x, camera_y)` in pixels and the detection ROI:

```text
normalized_x = (camera_x - roi_left) / roi_width       (mirrored: 1 - normalized_x)
normalized_y = (camera_y - roi_top)  / roi_height
raw_x = normalized_x * scale + offset_x
raw_y = normalized_y * scale + offset_y
hud_x = safe_left + raw_x * safe_width
hud_y = safe_top  + raw_y * safe_height
```

When `(hud_x, hud_y)` lies outside the safe area, the ring is replaced by an
arrow on the safe-area boundary pointing toward that position. Coordinates are
never clamped into a ring position.

```json
{
  "mapping": {
    "hud_safe_area": [0.05, 0.05, 0.90, 0.90],
    "scale": 1.0,
    "offset": [0.0, 0.0],
    "flip_x": false,
    "nominal_distance_m": 1.5
  }
}
```

## Procedure

1. Mount a printed `tag36h11` tag about **1.5 m** away (the nominal distance),
   roughly at eye height.
2. Start with `beasttagxr --calibrate --camera /dev/...`, or press `C` in the
   normal HUD.
3. Move the window to the VITURE output and wear the glasses.
4. The HUD shows a dimmed camera preview placed through the current mapping,
   the safe-area outline, a ring for each confirmed tag, and the current
   values.
5. Look so that the tag sits near the center of your view. Then adjust the
   mapping until the ring visually surrounds the real tag:

   | Key | Effect |
   |---|---|
   | Arrow keys | Offset by 0.005 per press (auto-repeat works) |
   | Shift + Left / Right | Scale −/+ 0.01 |
   | `F` | Toggle horizontal flip |
   | `R` | Reset scale, offset and flip to identity |
   | `Enter` | Accept |
   | `Escape` | Cancel and restore the previous mapping |

6. Check the alignment again with the tag near the edges of your view. If the
   ring drifts outward or inward, adjust the scale. If it is shifted, adjust
   the offset.
7. Press `Enter`. The mapping is applied immediately in memory. A `{"mapping":
   {...}}` fragment is printed to **stdout** and logged as
   `calibration_accepted`. Copy the fragment into your configuration file to
   keep it. The application does not write the file itself.

## Limitations

- Calibration is tuned for about 1.5 m. Alignment error grows at much shorter
  or longer distances, because the camera-to-eye parallax is not compensated.
- Scale is uniform. Per-axis scale and vertical flip are deferred until
  calibration data shows they are needed.
- Head motion is not compensated. VITURE Smooth Follow keeps the display
  centered, and the marks follow the camera image.
