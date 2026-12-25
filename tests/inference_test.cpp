// Needs a CUDA GPU and FRAMESHIFT_TEST_MODEL. Exit code 77 tells CTest "skipped".
#include <cuda_runtime.h>

#include <cstdlib>

#include "check.hpp"
#include "frameshift/backend.hpp"
#include "tinf/engine.h"
#include "tinf/tokenizer.h"

using namespace frameshift;

namespace {
std::string model_path;
const std::string prompt = "The three laws of motion are";
constexpr int length = 96;

std::vector<int> generate(LanguageBackend& model, int units) {
    std::vector<int> ids;
    model.begin(prompt, length, false);
    while (const int left = model.units_available()) {
        model.run(std::min(units, left));
        if (GeneratedToken t; model.take_token(t)) ids.push_back(t.id);
    }
    return ids;
}

// tinyinfer's own engine, which runs a decode step as one graph and is checked
// against a CPU implementation and Hugging Face in its own repository.
const std::vector<int>& reference() {
    static const std::vector<int> ids = [] {
        const tinf::ModelFile file(model_path);
        const tinf::Tokenizer tokenizer(file.tokenizer());
        const auto engine = tinf::make_gpu_engine(file, 512, {});
        std::vector<int> input{tokenizer.bos()}, out;
        for (const int id : tokenizer.encode(prompt)) input.push_back(id);
        int position = 0;
        for (const int id : input) engine->forward(id, position++);
        while (static_cast<int>(out.size()) < length && engine->argmax() != tokenizer.eos()) {
            out.push_back(engine->argmax());
            engine->forward(out.back(), position++);
        }
        return out;
    }();
    return ids;
}

size_t free_gpu_memory() {
    size_t free = 0, total = 0;
    CHECK(cudaMemGetInfo(&free, &total) == cudaSuccess);
    return free;
}

std::unique_ptr<LanguageBackend> load(int layers, int context = 512) {
    ModelOptions o;
    o.path = model_path;
    o.context = context;
    o.layers_per_unit = layers;
    return make_language_backend(o);
}
}  // namespace

TEST("split execution produces the reference tokens") {
    CHECK(reference().size() > 16);
    for (const int layers : {1, 3, 22}) {
        const auto model = load(layers);
        CHECK(generate(*model, 1) == reference());
        CHECK(generate(*model, 4) == reference());
    }
}

TEST("cancelling mid-token leaves no trace") {
    const auto model = load(2);
    model->begin("An unrelated prompt about cooking rice", 40, true);
    for (int i = 0; i < 101; ++i) model->run(1);
    model->cancel();
    CHECK(model->units_available() == 0);
    UnitCost cost(model->kinds());
    model->calibrate(cost);
    CHECK(cost.estimate(0) > 0);
    CHECK(generate(*model, 2) == reference());
}

TEST("limits are enforced") {
    const auto model = load(2, 64);
    CHECK_THROWS(model->begin(prompt, 64, false));
    CHECK_THROWS(model->begin(prompt, 0, false));
    model->begin(prompt, 5, false);
    CHECK_THROWS(model->run(model->units_available() + 1));
    CHECK(model->prompt_tokens() > 3);
    CHECK_THROWS(load(0));
    CHECK_THROWS(load(2, 1 << 20));
    ModelOptions huge;
    huge.path = model_path;
    huge.reserve_mb = 1 << 20;
    CHECK_THROWS(make_language_backend(huge));
}

TEST("repeated load and unload returns GPU memory") {
    generate(*load(2), 4);  // the first load also creates the CUDA context
    const size_t before = free_gpu_memory();
    for (int i = 0; i < 5; ++i) generate(*load(2), 4);
    CHECK(free_gpu_memory() + (32u << 20) > before);
}

TEST("compute results match the CPU recurrence") {
    ComputeOptions o;
    o.megabytes = 8;
    const auto backend = make_compute_backend(o);
    for (int i = 0; i < 300; ++i) backend->run(1 + i % 3);
    CHECK(backend->describe().find("64 samples verified") != std::string::npos);
}

int main() {
    const char* path = std::getenv("FRAMESHIFT_TEST_MODEL");
    if (!path) { std::printf("skipped: set FRAMESHIFT_TEST_MODEL to a .tinf file\n"); return 77; }
    model_path = path;
    return run_tests();
}
