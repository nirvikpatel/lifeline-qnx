// face_landmarks: run the MediaPipe face landmark model with ncnn and time it.
//
// Reads a 256 x 256 RGB face crop (work/input.bin from make_input.py: float32 values 0..1, NHWC), runs the model,
// prints how long each inference takes, and writes the 478 landmarks plus the face presence logit to a file, so
// compare.py can check them against onnxruntime on the PC.
//
// Usage: face_landmarks [-m model_prefix] [-i input.bin] [-o output.bin] [-n runs] [-t threads] [-f]
//   -m  loads <prefix>.ncnn.param and <prefix>.ncnn.bin (default: face_landmark)
//   -i  input file, 786,432 bytes (default: input.bin)
//   -o  output file: 1434 landmark floats (x, y, z per point) + 1 presence logit (default: output.bin)
//   -n  timed inferences after 5 warm-up runs (default: 100)
//   -t  ncnn threads (default: 1)
//   -f  store weights and activations as fp16 (default: off, plain fp32)
#include <net.h>   // ncnn
#include <cpu.h>   // ncnn: CPU feature checks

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

constexpr int kSize = 256;        // the model sees one 256 x 256 RGB image
constexpr int kLandmarks = 478;   // 468 face mesh points + 10 iris points
constexpr int kWarmup = 5;

double now_ms()
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) / 1e6;
}

// The value below which p percent of the sorted samples fall.
double percentile(const std::vector<double>& sorted, double p)
{
    size_t i = static_cast<size_t>(std::ceil(p / 100.0 * static_cast<double>(sorted.size())));
    return sorted[std::min(i == 0 ? 0 : i - 1, sorted.size() - 1)];
}

bool read_file(const char* path, void* data, size_t size)
{
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        std::perror(path);
        return false;
    }
    size_t n = std::fread(data, 1, size, f);
    bool extra = std::fgetc(f) != EOF;
    std::fclose(f);
    if (n != size || extra) {
        std::fprintf(stderr, "%s: expected exactly %zu bytes\n", path, size);
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv)
{
    std::string prefix = "face_landmark";
    const char* input_path = "input.bin";
    const char* output_path = "output.bin";
    int runs = 100;
    int threads = 1;
    bool fp16 = false;
    int opt;
    while ((opt = getopt(argc, argv, "m:i:o:n:t:f")) != -1) {
        switch (opt) {
        case 'm': prefix = optarg; break;
        case 'i': input_path = optarg; break;
        case 'o': output_path = optarg; break;
        case 'n': runs = std::atoi(optarg); break;
        case 't': threads = std::atoi(optarg); break;
        case 'f': fp16 = true; break;
        default:
            std::fprintf(stderr, "usage: %s [-m model_prefix] [-i input.bin] [-o output.bin] [-n runs] [-t threads] [-f]\n",
                         argv[0]);
            return 2;
        }
    }
    if (runs < 1 || runs > 100000 || threads < 1 || threads > 64) {
        std::fprintf(stderr, "runs must be 1..100000 and threads 1..64\n");
        return 2;
    }
#ifdef _SC_NPROCESSORS_ONLN
    const long online = sysconf(_SC_NPROCESSORS_ONLN);
#else
    const long online = -1;
#endif
    // ncnn counts CPUs itself on Linux, Android, Windows and macOS; elsewhere it reports 1 unless built with OpenMP.
    std::printf("CPU: %ld online (sysconf), ncnn counts %d; AVX2 %s, FMA %s, F16C %s, AVX-512 %s\n", online,
                ncnn::get_cpu_count(), ncnn::cpu_support_x86_avx2() ? "yes" : "no",
                ncnn::cpu_support_x86_fma() ? "yes" : "no", ncnn::cpu_support_x86_f16c() ? "yes" : "no",
                ncnn::cpu_support_x86_avx512() ? "yes" : "no");

    // 1. Load the model. Options must be set before load_param().
    ncnn::Net net;
    net.opt.num_threads = threads;
    net.opt.use_vulkan_compute = false;   // no GPU
    net.opt.use_fp16_storage = fp16;      // fp16 halves memory traffic but rounds every value
    net.opt.use_fp16_packed = fp16;
    net.opt.use_fp16_arithmetic = false;
    net.opt.use_bf16_storage = false;
    const std::string param = prefix + ".ncnn.param";
    const std::string bin = prefix + ".ncnn.bin";
    double t0 = now_ms();
    if (net.load_param(param.c_str()) != 0 || net.load_model(bin.c_str()) != 0) {
        std::fprintf(stderr, "cannot load %s / %s\n", param.c_str(), bin.c_str());
        return 1;
    }
    std::printf("model %s loaded in %.1f ms\n", prefix.c_str(), now_ms() - t0);

    // 2. Read the input. The ONNX input is NHWC [1, 256, 256, 3]. ncnn drops the batch and keeps the other three
    //    sizes in order, as c = 256, h = 256, w = 3. So each ncnn channel holds one image row: 256 pixels x RGB.
    //    The model's first layer (a Permute that pnnx added) turns this into the usual 3 x 256 x 256.
    std::vector<float> pixels(static_cast<size_t>(kSize) * kSize * 3);
    if (!read_file(input_path, pixels.data(), pixels.size() * sizeof(float))) return 1;
    ncnn::Mat in(3, kSize, kSize);   // w = 3, h = 256, c = 256
    for (int y = 0; y < kSize; ++y)
        std::memcpy(in.channel(y), &pixels[static_cast<size_t>(y) * kSize * 3], kSize * 3 * sizeof(float));

    // 3. Run it. An Extractor holds the intermediate results of one inference; make a new one for each run.
    ncnn::Mat landmarks, presence;
    auto infer = [&]() {
        ncnn::Extractor ex = net.create_extractor();
        return ex.input("in0", in) == 0 && ex.extract("out0", landmarks) == 0 && ex.extract("out1", presence) == 0;
    };
    t0 = now_ms();
    if (!infer()) {
        std::fprintf(stderr, "inference failed\n");
        return 1;
    }
    std::printf("first inference %.2f ms (includes one-time set-up)\n", now_ms() - t0);
    for (int i = 1; i < kWarmup; ++i) infer();

    std::vector<double> ms;
    ms.reserve(static_cast<size_t>(runs));
    for (int i = 0; i < runs; ++i) {
        t0 = now_ms();
        if (!infer()) {
            std::fprintf(stderr, "inference failed\n");
            return 1;
        }
        ms.push_back(now_ms() - t0);
    }
    double mean = 0;
    for (double v : ms) mean += v / static_cast<double>(ms.size());
    std::sort(ms.begin(), ms.end());
    std::printf("%d inferences, %d thread%s, %s: min %.2f  p50 %.2f  p99 %.2f  max %.2f  mean %.2f ms\n", runs, threads,
                threads == 1 ? "" : "s", fp16 ? "fp16 storage" : "fp32", ms.front(), percentile(ms, 50),
                percentile(ms, 99), ms.back(), mean);

    // 4. Read the results. Check the sizes, not total(): ncnn pads each channel for alignment.
    if (landmarks.w * landmarks.h * landmarks.d * landmarks.c != kLandmarks * 3 || landmarks.c != 1 || presence.w < 1) {
        std::fprintf(stderr, "unexpected output shapes: landmarks %dx%dx%d, presence %d\n", landmarks.w, landmarks.h,
                     landmarks.c, presence.w);
        return 1;
    }
    const float* p = static_cast<const float*>(landmarks.data);
    const float logit = static_cast<const float*>(presence.data)[0];
    std::printf("face presence %.4f (logit %.3f)\n", 1.0 / (1.0 + std::exp(-static_cast<double>(logit))), logit);
    std::printf("nose tip, landmark 1: x %.2f  y %.2f  z %.2f (crop pixels)\n", p[3], p[4], p[5]);

    FILE* f = std::fopen(output_path, "wb");
    if (!f || std::fwrite(p, sizeof(float), kLandmarks * 3, f) != kLandmarks * 3 || std::fwrite(&logit, sizeof(float), 1, f) != 1) {
        std::perror(output_path);
        if (f) std::fclose(f);
        return 1;
    }
    std::fclose(f);
    std::printf("wrote %s: %d landmarks + presence logit\n", output_path, kLandmarks);
    return 0;
}
