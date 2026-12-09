#include <llm.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define T 8
#define PROMPT 3

static int argmax_float(const float *x, int n)
{
    int best = 0;
    for (int i = 1; i < n; i++)
        if (x[i] > x[best])
            best = i;
    return best;
}

static int argmax_double(const double *x, int n)
{
    int best = 0;
    for (int i = 1; i < n; i++)
        if (x[i] > x[best])
            best = i;
    return best;
}

static int run_case(const char *model, const char *cubin, const char *backend,
                    int repeat, float *saved_logits, int *saved_tokens)
{
    llm_engine *e = llm_load(model, cubin, T);
    if (!e) {
        printf("fixture: backend=%s repeat=%d load FAIL\n", backend, repeat);
        return 1;
    }
    const llm_cfg *cfg = llm_config(e);
    int nv = cfg->n_vocab;
    int tokens[T];
    float *logits = malloc((size_t)T * nv * sizeof(*logits));
    double *ref = malloc((size_t)nv * sizeof(*ref));
    if (!logits || !ref)
        exit(1);
    tokens[0] = 1;
    tokens[1] = 5;
    tokens[2] = 9;
    double worst = 0;
    int failed = 0;
    printf("fixture: backend=%s repeat=%d prompt=1,5,9 tolerance=2.0e-03\n",
           backend, repeat);
    for (int p = 0; p < T; p++) {
        if (p >= PROMPT)
            tokens[p] = argmax_float(logits + (size_t)(p - 1) * nv, nv);
        llm_step(e, tokens[p], p, logits + (size_t)p * nv);
        llm_ref_forward(e, tokens, p + 1, ref);
        double diff = 0;
        int at = 0;
        for (int i = 0; i < nv; i++) {
            double d = fabs((double)logits[(size_t)p * nv + i] - ref[i]);
            if (d > diff) {
                diff = d;
                at = i;
            }
        }
        int ref_token = -1;
        if (p == PROMPT - 1) {
            int di = argmax_float(logits + (size_t)p * nv, nv);
            int ri = argmax_double(ref, nv);
            int di2 = -1, ri2 = -1;
            for (int i = 0; i < nv; i++) {
                if (i != di && (di2 < 0 || logits[(size_t)p * nv + i] >
                                logits[(size_t)p * nv + di2]))
                    di2 = i;
                if (i != ri && (ri2 < 0 || ref[i] > ref[ri2]))
                    ri2 = i;
            }
            printf("fixture: pos2_top2 device=%d:%.9e,%d:%.9e reference=%d:%.9e,%d:%.9e\n",
                   di, logits[(size_t)p * nv + di], di2, logits[(size_t)p * nv + di2],
                   ri, ref[ri], ri2, ref[ri2]);
        }
        if (p >= PROMPT) {
            llm_ref_forward(e, tokens, p, ref);
            ref_token = argmax_double(ref, nv);
        }
        int ok = diff <= 2e-3 && (p < PROMPT || tokens[p] == ref_token);
        failed |= !ok;
        if (diff > worst)
            worst = diff;
        printf("fixture: pos=%d token=%d max_abs_diff=%.9e ref_token=%d %s\n",
               p, tokens[p], diff, ref_token, ok ? "PASS" : "FAIL");
        if (p == 0)
            printf("fixture: first_divergence index=%d device=%.9e reference=%.9e\n",
                   at, logits[at], ref[at]);
    }
    printf("fixture: sequence:");
    for (int p = 0; p < T; p++)
        printf(" %d", tokens[p]);
    printf("\nfixture: worst_abs_diff=%.9e\n", worst);
    if (repeat == 0) {
        memcpy(saved_logits, logits, (size_t)T * nv * sizeof(*logits));
        memcpy(saved_tokens, tokens, sizeof(tokens));
    } else {
        int same = memcmp(saved_logits, logits, (size_t)T * nv * sizeof(*logits)) == 0 &&
                   memcmp(saved_tokens, tokens, sizeof(tokens)) == 0;
        printf("fixture: repeat_match=%s\n", same ? "yes" : "no");
        failed |= !same;
    }
    free(logits);
    free(ref);
    llm_free(e);
    return failed || worst > 2e-3;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s <gemma4.gguf> <ops.cubin>\n", argv[0]);
        return 2;
    }
    float logits[2][T * 256] = { { 0 } };
    int tokens[2][T] = { { 0 } };
    int failed = 0;
    for (int repeat = 0; repeat < 2; repeat++)
        failed |= run_case(argv[1], argv[2], "cubin", repeat,
                           logits[0], tokens[0]);
    for (int repeat = 0; repeat < 2; repeat++)
        failed |= run_case(argv[1], NULL, "descriptor", repeat,
                           logits[1], tokens[1]);
    int same_paths = memcmp(logits[0], logits[1], sizeof(logits[0])) == 0 &&
                     memcmp(tokens[0], tokens[1], sizeof(tokens[0])) == 0;
    printf("fixture: cubin_descriptor_match=%s\n", same_paths ? "yes" : "no");
    printf("fixture: %s\n", failed || !same_paths ? "FAIL" : "PASS");
    return failed || !same_paths;
}
