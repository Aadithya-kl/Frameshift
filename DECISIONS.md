# Decisions

| # | Decision | Why | Cost |
|---|---|---|---|
| 1 | Observe frames through per-process GPU queue counters | Works without administrator rights, injection or changes to the application. Event tracing was refused on the development machine. | Interface is reserved by Microsoft and shows GPU work, not display. |
| 2 | One submission of at most four units (about 1.5 ms) at a time, waited for | Submitted CUDA work cannot be recalled. This bounds how long a frame can be blocked. | About a tenth of peak throughput at two layers per unit. |
| 3 | Split inference by layer groups, not tokens | A whole token takes about 4.6 ms, more than many gaps. State stays on the GPU between groups, so splitting changes no result. | One CUDA graph per group. |
| 4 | Derive the backend from tinyinfer | Its decoding step is already a CUDA graph and its licence is MIT. llama.cpp offers no yield point inside a token without patching. | Few supported models, slow prompts. |
| 5 | Policies are pure functions of an observation | The simulator and the runtime run the same code, and tests are deterministic. | The caller must pass everything in. |
| 6 | Compare with the best static mix, not with "unrestricted" | Beating an unthrottled background task is easy and says nothing about adaptation. | Many more trials. |
| 7 | Measure throughput in model steps inside the frame window | Tokens per second counts prompt reading as zero, which penalises slow conditions. | One more number to explain. |
| 8 | Fix the analysis before the main run | Choosing metrics after seeing results invites fooling oneself. | Early mistakes stay visible as listed changes. |
| 9 | Drop cost samples taken under contention | They measure waiting. Keeping them stopped inference altogether. | A real slowdown is noticed after 32 contended units. |
| 10 | Viewers use shared memory, not a socket | No open port, and a viewer crash cannot stall the scheduler. | Same machine and user only. |
| 11 | Python talks to a child process | No binding to build, and a crash in the driver cannot take Python down. | One process per model. |
| 12 | Keep `hybrid` as the default although `deadline` misses fewer frames | `deadline` runs nothing beside an application that fills the GPU. | More missed frames under changing load; see the roadmap. |
| 13 | No learned guard time in `hybrid` | It ratcheted up to half a frame period and cost most of the throughput in long runs. | A constant margin cannot adapt to unusual jitter. |
| 14 | MIT licence | Matches tinyinfer, Dear ImGui and ImPlot. | No patent grant, unlike Apache-2.0. |
