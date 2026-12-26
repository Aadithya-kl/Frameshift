# Roadmap

Ordered by how much each item would teach. No dates are promised.

1. **A smarter minimum share.** `hybrid` grants its share even when gaps are about to come.
   Under changing load that cost 11 points more missed frames for no extra throughput.
   It should do so only when there is evidence that no gaps exist, then be tested on
   scenarios not used for the design.
2. **More hardware.** Everything so far comes from one RTX 3050 laptop. Desktop cards,
   where the display is attached to the NVIDIA GPU, may behave differently.
3. **Real games.** The scene is synthetic. Commercial games need display-level timing,
   which needs PresentMon and a user in the Performance Log Users group.
4. **Foregrounds that queue frames.** Gap scheduling depends on the GPU queue draining
   between frames. Engines that keep it full leave no visible gap.
5. **Batched prompt reading.** The backend reads a prompt one token at a time.
6. **System scheduling underneath.** Idle GPU priority did well with a frame limit and
   should be combined with `deadline`. NVIDIA Compute in Graphics is untested.
7. **Other backends.** `Backend` is a small interface. llama.cpp would bring more models, but
   needs a way to yield between layers.
