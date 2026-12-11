/* ports/onnx/test/ortcheck.c -- smallest honest test of an ONNX Runtime build for QNX.
 *
 *     ortcheck [model.onnx]          default add_relu.onnx in the working directory
 *
 * Loads the model that make_model.py writes (Y = Relu(A + B), float [1,4]), runs it once on fixed
 * input and checks every output value, then runs it again RUNS times and prints the mean time of
 * one run. Uses the C API only (onnxruntime_c_api.h), so it links no C++ runtime of its own.
 * Exit 0 only when every value is exactly right. The time is whatever machine ran it; it is not a
 * claim about any target.
 *
 * C11, not part of the qnx/ tree: it links a third-party library, which qnx/ must not (D-21). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "onnxruntime_c_api.h"

#define RUNS 200

static const OrtApi *g_api;

#define CK(call)                                                                      \
    do {                                                                              \
        OrtStatus *st_ = (call);                                                      \
        if (st_ != NULL) {                                                            \
            fprintf(stderr, "ortcheck: %s: %s\n", #call, g_api->GetErrorMessage(st_)); \
            g_api->ReleaseStatus(st_);                                                \
            return 1;                                                                 \
        }                                                                             \
    } while (0)

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
    const char *model = argc > 1 ? argv[1] : "add_relu.onnx";
    const OrtApiBase *base = OrtGetApiBase();
    g_api = base->GetApi(ORT_API_VERSION);
    if (g_api == NULL) {
        fprintf(stderr, "ortcheck: library does not offer API version %d\n", ORT_API_VERSION);
        return 1;
    }
    printf("onnxruntime %s, api %d\n", base->GetVersionString(), ORT_API_VERSION);

    OrtEnv *env = NULL;
    OrtSessionOptions *opts = NULL;
    OrtSession *sess = NULL;
    OrtMemoryInfo *mem = NULL;
    CK(g_api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "wfs", &env));
    CK(g_api->CreateSessionOptions(&opts));
    CK(g_api->SetIntraOpNumThreads(opts, 1));
    CK(g_api->CreateSession(env, model, opts, &sess));
    CK(g_api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mem));

    float a[4] = {1.0f, -2.0f, 3.0f, -4.0f};
    float b[4] = {0.5f, 1.0f, -5.0f, 2.0f};
    const float want[4] = {1.5f, 0.0f, 0.0f, 0.0f};       /* Relu(A + B), exact in float */
    int64_t shape[2] = {1, 4};
    OrtValue *va = NULL, *vb = NULL;
    CK(g_api->CreateTensorWithDataAsOrtValue(mem, a, sizeof a, shape, 2,
                                             ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &va));
    CK(g_api->CreateTensorWithDataAsOrtValue(mem, b, sizeof b, shape, 2,
                                             ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &vb));
    const char *in_names[2] = {"A", "B"};
    const char *out_names[1] = {"Y"};
    const OrtValue *ins[2] = {va, vb};

    int bad = 0;
    double t0 = 0.0;
    for (int r = 0; r <= RUNS; r++) {
        OrtValue *out = NULL;
        if (r == 1) {
            t0 = now_s();                                  /* run 0 is warm-up, not timed */
        }
        CK(g_api->Run(sess, NULL, in_names, ins, 2, out_names, 1, &out));
        float *y = NULL;
        CK(g_api->GetTensorMutableData(out, (void **)&y));
        if (r == 0) {
            for (int i = 0; i < 4; i++) {
                printf("y[%d] = %g (want %g)\n", i, (double)y[i], (double)want[i]);
                bad += y[i] != want[i];
            }
        } else if (memcmp(y, want, sizeof want) != 0) {
            bad++;
        }
        g_api->ReleaseValue(out);
    }
    const double dt = now_s() - t0;
    printf("runs %d, mean %.1f us per run (this machine)\n", RUNS, dt / RUNS * 1e6);
    printf("ortcheck: %s\n", bad == 0 ? "PASS" : "FAIL");

    g_api->ReleaseValue(vb);
    g_api->ReleaseValue(va);
    g_api->ReleaseMemoryInfo(mem);
    g_api->ReleaseSession(sess);
    g_api->ReleaseSessionOptions(opts);
    g_api->ReleaseEnv(env);
    return bad == 0 ? 0 : 1;
}
