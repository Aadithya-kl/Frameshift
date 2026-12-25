# Telemetry

## Source

Windows keeps GPU statistics per process and engine, which Task Manager displays.
`D3DKMTQueryStatistics` returns them, including how many render packets a process has
submitted and how many have completed. FrameShift samples these two numbers for the 3D
engine. If they differ, the application has GPU work queued or running.

This works for an ordinary user. The usual alternative, event tracing (used by
PresentMon), needs administrator rights or membership of the Performance Log Users group;
on the development machine Windows refused it.

`FrameTracker` turns the samples into frames: idle to busy starts one, busy to idle ends
it, and pauses under 0.3 ms do not split it. Work submitted and finished between two
samples still counts as a frame.

## Limits

- The interface is documented for driver developers and marked as reserved. A Windows
  update could change it. If reads fail, telemetry becomes invalid and policies fall back.
- A span is GPU work, not display. It cannot show when a frame reached the screen.
- An application whose queue never drains shows no frame boundaries. Budget
  policies and `hybrid` then give inference only its minimum share; `deadline` gives it
  nothing. If the queue drains only for moments, `deadline` and `hybrid` may take such a
  moment for idleness and run one unit.
- Applications that render from several processes are observed through one of them: the
  first process of the given name that has work on the GPU.
- Protected processes may deny access. That counts as lost telemetry, not as idleness.

## Missing values

A sensor that cannot be read is an empty `optional`, `null` in JSON and a dash on
screen. It is never zero.
