# Roadmap

Ordered by how much each item would teach. No dates are promised.

1. **More hardware.** Everything so far comes from one RTX 3050 laptop. Desktop cards,
   where the display is attached to the NVIDIA GPU, may behave differently.
2. **Real games.** The scene is synthetic. Commercial games need display-level timing,
   which needs PresentMon and a user in the Performance Log Users group.
3. **Foregrounds that queue frames.** Gap scheduling depends on the GPU queue draining
   between frames. Engines that keep it full leave no visible gap.
4. **Batched prompt reading.** The backend reads a prompt one token at a time.
5. **NVIDIA Compute in Graphics.** The driver offers its own background scheduling. It
   should be compared with, or used beneath, these policies.
6. **Other backends.** `Backend` has five methods. llama.cpp would bring more models, but
   needs a way to yield between layers.
