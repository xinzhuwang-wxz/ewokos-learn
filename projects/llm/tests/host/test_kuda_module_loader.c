#include <kuda.h>
#include <stdio.h>

static int n_pass, n_fail;

static const char *error_name(CUresult rc)
{
    const char *name = NULL;
    return kuGetErrorName(rc, &name) == KUDA_SUCCESS ? name : "UNKNOWN";
}

static void expect_rc(const char *label, CUresult got, CUresult want)
{
    int ok = got == want;
    n_pass += ok;
    n_fail += !ok;
    printf("%s: got=%s want=%s %s\n", label, error_name(got), error_name(want),
           ok ? "PASS" : "FAIL");
}

static void expect_true(const char *label, int ok)
{
    n_pass += ok;
    n_fail += !ok;
    printf("%s: %s\n", label, ok ? "PASS" : "FAIL");
}

static void expect_valid(const char *path, const char *label)
{
    char op[160];
    CUmodule mod = NULL;
    CUfunction fn = NULL;
    snprintf(op, sizeof(op), "%s load", label);
    CUresult rc = kuModuleLoad(&mod, path);
    expect_rc(op, rc, KUDA_SUCCESS);
    if (rc != KUDA_SUCCESS)
        return;
    snprintf(op, sizeof(op), "%s vec_add lookup", label);
    expect_rc(op, kuModuleGetFunction(&fn, mod, "vec_add"), KUDA_SUCCESS);
    snprintf(op, sizeof(op), "%s missing-kernel lookup", label);
    expect_rc(op, kuModuleGetFunction(&fn, mod, "not_a_kernel"), KUDA_ERROR_NOT_FOUND);
    snprintf(op, sizeof(op), "%s unload", label);
    expect_rc(op, kuModuleUnload(mod), KUDA_SUCCESS);
    snprintf(op, sizeof(op), "%s stale unload", label);
    expect_rc(op, kuModuleUnload(mod), KUDA_ERROR_INVALID_VALUE);
}

int main(int argc, char **argv)
{
    if (argc != 6) {
        fprintf(stderr, "usage: %s <ops.cubin> <ops.fatbin> <invalid-cubin> <invalid-fatbin> <missing>\n", argv[0]);
        return 2;
    }
    expect_rc("init", kuInit(0), KUDA_SUCCESS);
    int ndev = 0;
    expect_rc("device count", kuDeviceGetCount(&ndev), KUDA_SUCCESS);
    expect_true("one sim device", ndev == 1);
    CUdevice dev;
    expect_rc("device get", kuDeviceGet(&dev, 0), KUDA_SUCCESS);
    CUcontext ctx = NULL;
    expect_rc("context create", kuCtxCreate(&ctx, 0, dev), KUDA_SUCCESS);
    if (!ctx)
        return 1;

    int major = 0, minor = 0;
    expect_rc("compute capability query", kuDeviceComputeCapability(&major, &minor, dev),
              KUDA_SUCCESS);
    expect_true("generic sim selects sm_87", major == 8 && minor == 7);

    expect_valid(argv[1], "cubin");
    expect_valid(argv[2], "fatbin");
    CUmodule mod = NULL;
    expect_rc("invalid cubin", kuModuleLoad(&mod, argv[3]), KUDA_ERROR_INVALID_IMAGE);
    expect_rc("truncated fatbin", kuModuleLoad(&mod, argv[4]), KUDA_ERROR_INVALID_IMAGE);
    expect_rc("missing image", kuModuleLoad(&mod, argv[5]), KUDA_ERROR_FILE_NOT_FOUND);
    expect_valid(argv[1], "cubin recovery");
    expect_rc("context destroy", kuCtxDestroy(ctx), KUDA_SUCCESS);
    printf("module loader: %d passed, %d failed\n", n_pass, n_fail);
    return n_fail != 0;
}
