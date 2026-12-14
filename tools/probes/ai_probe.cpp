// G3 probe: load the face landmark model with ncnn and time inferences on the QNX VM.
//
// Usage: ai_probe [-m model_prefix] [-n count] [-t threads] [-i rgb_file] [-f]
//   -m  path without extension; loads <prefix>.ncnn.param and <prefix>.ncnn.bin (default models/face_landmark)
//   -n  timed inferences after 5 warm-up runs (default 100)
//   -t  ncnn threads (default 1, as in the design)
//   -i  raw 256x256 RGB24 file (196608 bytes); default is a fixed synthetic pattern (timing does not depend
//       on image content for this network: no data-dependent branches)
//   -f  allow fp16 storage (default off: fp32 matches onnxruntime to 4e-4 px)
// Prints min, p50, p99, max and mean ms per inference, the presence probability and landmark 1 (nose tip).
#include <net.h>  // ncnn (its CMake package puts include/ncnn on the include path)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

constexpr int kSize = 256;
constexpr int kLandmarks = 478;

uint64_t now_ns()
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ull + static_cast<uint64_t>(ts.tv_nsec);
}

bool load_rgb(const char* path, std::vector<uint8_t>& rgb)
{
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        std::perror(path);
        return false;
    }
    size_t n = std::fread(rgb.data(), 1, rgb.size(), f);
    std::fclose(f);
    if (n != rgb.size()) {
        std::fprintf(stderr, "%s: expected %zu bytes, got %zu\n", path, rgb.size(), n);
        return false;
    }
    return true;
}

double pct(const std::vector<double>& sorted, double p)
{
    size_t i = static_cast<size_t>(std::ceil(p / 100.0 * static_cast<double>(sorted.size()))) - 1;
    return sorted[std::min(i, sorted.size() - 1)];
}

}  // namespace

int main(int argc, char** argv)
{
    std::string prefix = "models/face_landmark";
    int count = 100;
    int threads = 1;
    const char* image = nullptr;
    bool fp16 = false;
    int opt;
    while ((opt = getopt(argc, argv, "m:n:t:i:f")) != -1) {
        switch (opt) {
        case 'm': prefix = optarg; break;
        case 'n': count = std::atoi(optarg); break;
        case 't': threads = std::atoi(optarg); break;
        case 'i': image = optarg; break;
        case 'f': fp16 = true; break;
        default:
            std::fprintf(stderr, "usage: %s [-m prefix] [-n count] [-t threads] [-i rgb_file] [-f]\n", argv[0]);
            return 2;
        }
    }
    if (count < 1 || count > 100000 || threads < 1 || threads > 16) {
        std::fprintf(stderr, "count must be 1..100000 and threads 1..16\n");
        return 2;
    }

    std::vector<uint8_t> rgb(static_cast<size_t>(kSize) * kSize * 3);
    if (image) {
        if (!load_rgb(image, rgb)) return 1;
    } else {
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x) {
                uint8_t* p = &rgb[(static_cast<size_t>(y) * kSize + x) * 3];
                p[0] = static_cast<uint8_t>(x);
                p[1] = static_cast<uint8_t>(y);
                p[2] = static_cast<uint8_t>((x + y) / 2);
            }
    }

    ncnn::Net net;
    net.opt.num_threads = threads;
    net.opt.use_vulkan_compute = false;
    net.opt.use_fp16_storage = fp16;
    net.opt.use_fp16_packed = fp16;
    net.opt.use_fp16_arithmetic = false;
    net.opt.use_bf16_storage = false;
    const std::string param = prefix + ".ncnn.param";
    const std::string bin = prefix + ".ncnn.bin";
    uint64_t t0 = now_ns();
    if (net.load_param(param.c_str()) != 0) {
        std::fprintf(stderr, "cannot load %s\n", param.c_str());
        return 1;
    }
    if (net.load_model(bin.c_str()) != 0) {
        std::fprintf(stderr, "cannot load %s\n", bin.c_str());
        return 1;
    }
    double load_ms = static_cast<double>(now_ns() - t0) / 1e6;

    // The converted graph keeps the ONNX NHWC input [256,256,3] as an ncnn Mat with w=3, h=256 (x), c=256 (y),
    // so each ncnn channel is one image row of RGB floats in [0, 1].
    ncnn::Mat in(3, kSize, kSize);
    if (in.empty()) {
        std::fprintf(stderr, "input allocation failed\n");
        return 1;
    }
    for (int y = 0; y < kSize; ++y) {
        float* row = in.channel(y);
        const uint8_t* src = &rgb[static_cast<size_t>(y) * kSize * 3];
        for (int i = 0; i < kSize * 3; ++i) row[i] = static_cast<float>(src[i]) / 255.0f;
    }

    ncnn::Mat landmarks, presence;
    auto run = [&]() -> bool {
        ncnn::Extractor ex = net.create_extractor();
        if (ex.input("in0", in) != 0) return false;
        if (ex.extract("out0", landmarks) != 0) return false;
        return ex.extract("out1", presence) == 0;
    };

    for (int i = 0; i < 5; ++i)
        if (!run()) {
            std::fprintf(stderr, "inference failed\n");
            return 1;
        }
    std::vector<double> ms;
    ms.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        uint64_t a = now_ns();
        if (!run()) {
            std::fprintf(stderr, "inference failed\n");
            return 1;
        }
        ms.push_back(static_cast<double>(now_ns() - a) / 1e6);
    }
    // total() includes per-channel alignment padding, so check the dimensions instead.
    if (landmarks.w * landmarks.h * landmarks.d * landmarks.c != kLandmarks * 3 || landmarks.c != 1 ||
        presence.w < 1) {
        std::fprintf(stderr, "unexpected output shapes: landmarks %dx%dx%d, presence %d\n", landmarks.w,
                     landmarks.h, landmarks.c, presence.w);
        return 1;
    }
    double mean = 0;
    for (double v : ms) mean += v;
    mean /= static_cast<double>(ms.size());
    std::sort(ms.begin(), ms.end());

    const float* lm = static_cast<const float*>(landmarks.data);
    float logit = static_cast<const float*>(presence.data)[0];
    std::printf("model %s, threads %d, fp16 storage %s, load %.1f ms\n", prefix.c_str(), threads,
                fp16 ? "on" : "off", load_ms);
    std::printf("inferences %d: min %.2f p50 %.2f p99 %.2f max %.2f mean %.2f ms\n", count, ms.front(),
                pct(ms, 50), pct(ms, 99), ms.back(), mean);
    std::printf("presence %.4f (logit %.3f), landmark 1 = (%.2f, %.2f, %.2f)\n",
                1.0 / (1.0 + std::exp(-static_cast<double>(logit))), logit, lm[3], lm[4], lm[5]);
    return 0;
}
