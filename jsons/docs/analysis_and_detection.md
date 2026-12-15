# Analysis and detection

[Module User Guide](README.md) › Analysis and detection

Modules that measure a signal: its level, envelope, statistics or clipping.

| Module | Function |
| --- | --- |
| [Clipping Detector](clipping_detector.md) | Per-channel clipping flag. |
| [Envelope Detector](envelope_detector.md) | Follows the signal magnitude with separate attack (rising) and release (falling) time constants. |
| [Frame Statistics](frame_statistics.md) | One statistic across the channels at every sample time of a planar frame: [num_channels, num_samples] in, one row of num_samples values out. |
| [Sub Block Statistics](sub_block_statistics.md) | Statistics of the sub-blocks of a planar multichannel block, per channel or over all channels, or one running statistic over every block since start (stream mode). |
| [Peak Absolute Value](peak_absolute_value.md) | Maximum absolute value of every input row. |
| [RMS Smoothed](rms_smoothed.md) | Smoothed RMS of a block, pooled over all channels: one value per block, lowpass-filtered across blocks. |
