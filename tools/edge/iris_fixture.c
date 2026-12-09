#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CLASS_COUNT 3
#define FEATURE_COUNT 2
#define SAMPLE_COUNT 3
#define TOLERANCE 1e-8

struct fixture {
    double coefficients[CLASS_COUNT][FEATURE_COUNT];
    double intercept[CLASS_COUNT];
    double inputs[SAMPLE_COUNT][FEATURE_COUNT];
    double probabilities[SAMPLE_COUNT][CLASS_COUNT];
    int32_t classes[SAMPLE_COUNT];
};

static int read_bytes(FILE *file, void *buffer, size_t size)
{
    return fread(buffer, 1, size, file) == size;
}

static int finite_fixture(const struct fixture *fixture)
{
    for (int class_id = 0; class_id < CLASS_COUNT; class_id++) {
        if (!isfinite(fixture->intercept[class_id]))
            return 0;
        for (int feature = 0; feature < FEATURE_COUNT; feature++)
            if (!isfinite(fixture->coefficients[class_id][feature]))
                return 0;
    }
    for (int sample = 0; sample < SAMPLE_COUNT; sample++) {
        for (int feature = 0; feature < FEATURE_COUNT; feature++)
            if (!isfinite(fixture->inputs[sample][feature]))
                return 0;
        for (int class_id = 0; class_id < CLASS_COUNT; class_id++)
            if (!isfinite(fixture->probabilities[sample][class_id]))
                return 0;
    }
    return 1;
}

static int load_fixture(const char *path, struct fixture *fixture)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return 0;

    unsigned char magic[8];
    uint32_t header[4];
    int ok = read_bytes(file, magic, sizeof(magic)) &&
             memcmp(magic, "EWOKAI01", sizeof(magic)) == 0 &&
             read_bytes(file, header, sizeof(header)) &&
             header[0] == CLASS_COUNT && header[1] == FEATURE_COUNT &&
             header[2] == SAMPLE_COUNT && header[3] == 0 &&
             read_bytes(file, fixture->coefficients, sizeof(fixture->coefficients)) &&
             read_bytes(file, fixture->intercept, sizeof(fixture->intercept)) &&
             read_bytes(file, fixture->inputs, sizeof(fixture->inputs)) &&
             read_bytes(file, fixture->probabilities, sizeof(fixture->probabilities)) &&
             read_bytes(file, fixture->classes, sizeof(fixture->classes)) &&
             fgetc(file) == EOF && !ferror(file) && finite_fixture(fixture);
    fclose(file);
    if (!ok)
        return 0;
    for (int sample = 0; sample < SAMPLE_COUNT; sample++)
        if (fixture->classes[sample] < 0 || fixture->classes[sample] >= CLASS_COUNT)
            return 0;
    return 1;
}

static int argmax(const double *values)
{
    int best = 0;
    for (int class_id = 1; class_id < CLASS_COUNT; class_id++)
        if (values[class_id] > values[best])
            best = class_id;
    return best;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: iris_fixture <fixture.bin>\n");
        return 64;
    }

    struct fixture fixture;
    if (!load_fixture(argv[1], &fixture)) {
        printf("iris_fixture: invalid fixture\n");
        return 2;
    }

    double worst_diff = 0.0;
    int failed = 0;
    printf("iris_fixture: backend=cpu-double tolerance=%.1e\n", TOLERANCE);
    for (int sample = 0; sample < SAMPLE_COUNT; sample++) {
        double logits[CLASS_COUNT];
        double probabilities[CLASS_COUNT];
        double maximum;
        double sum = 0.0;
        double sample_diff = 0.0;

        for (int class_id = 0; class_id < CLASS_COUNT; class_id++) {
            logits[class_id] = fixture.intercept[class_id];
            for (int feature = 0; feature < FEATURE_COUNT; feature++)
                logits[class_id] += fixture.coefficients[class_id][feature] *
                                    fixture.inputs[sample][feature];
            if (class_id == 0 || logits[class_id] > maximum)
                maximum = logits[class_id];
        }
        for (int class_id = 0; class_id < CLASS_COUNT; class_id++) {
            probabilities[class_id] = exp(logits[class_id] - maximum);
            sum += probabilities[class_id];
        }
        for (int class_id = 0; class_id < CLASS_COUNT; class_id++) {
            probabilities[class_id] /= sum;
            double diff = fabs(probabilities[class_id] -
                               fixture.probabilities[sample][class_id]);
            if (diff > sample_diff)
                sample_diff = diff;
        }
        if (sample_diff > worst_diff)
            worst_diff = sample_diff;

        int predicted = argmax(probabilities);
        int ok = predicted == fixture.classes[sample] &&
                 argmax(fixture.probabilities[sample]) == fixture.classes[sample] &&
                 sample_diff <= TOLERANCE;
        if (!ok)
            failed = 1;
        printf("iris_fixture: sample=%d predicted=%d reference=%d "
               "probabilities=%.12f,%.12f,%.12f max_abs_diff=%.9e %s\n",
               sample, predicted, fixture.classes[sample], probabilities[0],
               probabilities[1], probabilities[2], sample_diff,
               ok ? "PASS" : "FAIL");
    }
    printf("iris_fixture: worst_abs_diff=%.9e\n", worst_diff);
    printf("iris_fixture: %s\n", failed ? "FAIL" : "PASS");
    return failed ? 1 : 0;
}
