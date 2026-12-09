#include <kuda.h>
#include <stdio.h>
#include <stdlib.h>

#define N 1024
#define THREADS 256

static int check(CUresult rc, const char *op)
{
    const char *name = NULL;
    if (rc == KUDA_SUCCESS)
        return 0;
    kuGetErrorName(rc, &name);
    fprintf(stderr, "vectorAdd: %s: %s (%d)\n", op, name ? name : "UNKNOWN", rc);
    return 1;
}

static int run_vector_add(const char *path)
{
    CUmodule mod = NULL;
    CUfunction fn = NULL;
    CUdeviceptr da = 0, db = 0, dc = 0;
    float *a = NULL, *b = NULL, *out = NULL;
    int rc = 1;

    if (check(kuModuleLoad(&mod, path), "module load") ||
        check(kuModuleGetFunction(&fn, mod, "vadd"), "vadd lookup"))
        goto out;

    a = (float *)malloc(N * sizeof(*a));
    b = (float *)malloc(N * sizeof(*b));
    out = (float *)malloc(N * sizeof(*out));
    if (!a || !b || !out) {
        fprintf(stderr, "vectorAdd: host allocation failed\n");
        goto out;
    }
    for (int i = 0; i < N; i++) {
        a[i] = (float)i * 0.5f;
        b[i] = (float)i * 2.0f;
        out[i] = -1.0f;
    }

    if (check(kuMemAlloc(&da, N * sizeof(*a)), "allocate a") ||
        check(kuMemAlloc(&db, N * sizeof(*b)), "allocate b") ||
        check(kuMemAlloc(&dc, N * sizeof(*out)), "allocate c") ||
        check(kuMemcpyHtoD(da, a, N * sizeof(*a)), "copy a") ||
        check(kuMemcpyHtoD(db, b, N * sizeof(*b)), "copy b"))
        goto out;

    void *args[] = { &da, &db, &dc };
    if (check(kuLaunchKernel(fn, N / THREADS, 1, 1, THREADS, 1, 1,
                             0, NULL, args, NULL), "launch") ||
        check(kuCtxSynchronize(), "synchronize") ||
        check(kuMemcpyDtoH(out, dc, N * sizeof(*out)), "copy c"))
        goto out;

    for (int i = 0; i < N; i++) {
        float expected = a[i] + b[i];
        if (out[i] != expected) {
            fprintf(stderr, "vectorAdd: mismatch[%d]: got=%f want=%f\n",
                    i, out[i], expected);
            goto out;
        }
    }
    printf("vectorAdd: %s: PASS (%d elements)\n", path, N);
    rc = 0;

out:
    free(a);
    free(b);
    free(out);
    if (dc)
        kuMemFree(dc);
    if (db)
        kuMemFree(db);
    if (da)
        kuMemFree(da);
    if (mod)
        kuModuleUnload(mod);
    return rc;
}

int main(int argc, char **argv)
{
    const char *image = argc > 1 ? argv[1] : "/lib/kuda/vectorAdd.sm_87.cubin";
    CUcontext ctx = NULL;
    int rc = 1;

    if (argc > 3) {
        fprintf(stderr, "usage: %s [cubin-or-fatbin [invalid-image]]\n", argv[0]);
        return 2;
    }
    if (check(kuInit(0), "init") || check(kuCtxCreate(&ctx, 0, 0), "context create"))
        return 1;
    if (run_vector_add(image))
        goto out;

    if (argc == 3) {
        CUmodule bad = NULL;
        CUresult load_rc = kuModuleLoad(&bad, argv[2]);
        if (load_rc != KUDA_ERROR_INVALID_IMAGE) {
            if (load_rc == KUDA_SUCCESS)
                kuModuleUnload(bad);
            check(load_rc, "invalid image was not rejected");
            goto out;
        }
        printf("vectorAdd: invalid image rejected: KUDA_ERROR_INVALID_IMAGE\n");
        if (run_vector_add(image))
            goto out;
        printf("vectorAdd: loader recovery PASS\n");
    }
    rc = 0;

out:
    kuCtxDestroy(ctx);
    return rc;
}
