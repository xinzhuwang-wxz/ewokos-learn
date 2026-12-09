#!/usr/bin/env python3
import hashlib
import json
import platform
import struct
import sys
from pathlib import Path

import numpy as np
import scipy
import sklearn
from sklearn.datasets import load_iris
from sklearn.linear_model import LogisticRegression

MAGIC = b"EWOKAI01"
CLASS_COUNT = 3
FEATURE_COUNT = 2
SAMPLE_INDICES = [0, 50, 100]
TOLERANCE = 1e-8


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def write_json(path, value):
    Path(path).write_text(json.dumps(value, indent=2, sort_keys=True) + "\n",
                          encoding="utf-8")


def main():
    if len(sys.argv) != 5:
        raise SystemExit(
            "usage: generate_iris_fixture.py <model.bin> <reference.json> "
            "<hashes.json> <invalid-input.txt>")

    model_path, reference_path, hashes_path, invalid_path = sys.argv[1:]
    iris = load_iris()
    features = np.asarray(iris.data[:, :FEATURE_COUNT], dtype=np.float64)
    target = np.asarray(iris.target, dtype=np.int32)
    classifier = LogisticRegression(C=1e5, max_iter=1000)
    classifier.fit(features, target)

    samples = np.ascontiguousarray(features[SAMPLE_INDICES], dtype="<f8")
    probabilities = np.ascontiguousarray(classifier.predict_proba(samples),
                                         dtype="<f8")
    predictions = np.ascontiguousarray(classifier.predict(samples), dtype="<i4")
    coefficients = np.ascontiguousarray(classifier.coef_, dtype="<f8")
    intercept = np.ascontiguousarray(classifier.intercept_, dtype="<f8")

    header = struct.pack("<8sIIII", MAGIC, CLASS_COUNT, FEATURE_COUNT,
                         len(SAMPLE_INDICES), 0)
    model = (header + coefficients.tobytes() + intercept.tobytes() +
             samples.tobytes() + probabilities.tobytes() + predictions.tobytes())
    Path(model_path).write_bytes(model)

    sample_records = []
    for ordinal, index in enumerate(SAMPLE_INDICES):
        sample_records.append({
            "dataset_index": index,
            "features": samples[ordinal].tolist(),
            "reference_class": int(predictions[ordinal]),
            "reference_class_name": iris.target_names[predictions[ordinal]],
            "reference_probabilities": probabilities[ordinal].tolist(),
            "dataset_target": int(target[index]),
            "dataset_target_name": iris.target_names[target[index]],
        })

    reference = {
        "format": "ewokos-iris-fixture-v1",
        "upstream": {
            "example": "Logistic Regression 3-class Classifier",
            "example_url": "https://github.com/scikit-learn/scikit-learn/blob/1.5.2/examples/linear_model/plot_iris_logistic.py",
            "example_license": "BSD-3-Clause",
            "dataset": "UCI Iris",
            "dataset_url": "https://archive.ics.uci.edu/dataset/53/iris",
            "dataset_license": "CC-BY-4.0",
        },
        "versions": {
            "python": platform.python_version(),
            "numpy": np.__version__,
            "scipy": scipy.__version__,
            "scikit-learn": sklearn.__version__,
        },
        "training": {
            "features": [0, 1],
            "feature_names": list(iris.feature_names[:FEATURE_COUNT]),
            "class_count": CLASS_COUNT,
            "sample_count": int(features.shape[0]),
            "C": 1e5,
            "solver": "lbfgs",
            "max_iter": 1000,
            "n_iter": classifier.n_iter_.tolist(),
            "fit_intercept": True,
        },
        "model": {
            "coefficients": coefficients.tolist(),
            "intercept": intercept.tolist(),
            "byte_order": "little-endian",
            "binary_layout": [
                "8s magic EWOKAI01",
                "u32 classes=3",
                "u32 features=2",
                "u32 samples=3",
                "u32 reserved=0",
                "f64 coefficients[3][2]",
                "f64 intercept[3]",
                "f64 inputs[3][2]",
                "f64 reference_probabilities[3][3]",
                "i32 reference_classes[3]",
            ],
        },
        "samples": sample_records,
        "class_names": iris.target_names.tolist(),
        "acceptance": {
            "probability_absolute_tolerance": TOLERANCE,
            "class_comparison": "exact",
        },
    }
    write_json(reference_path, reference)

    invalid = Path(invalid_path).read_bytes()
    hashes = {
        "model_file": Path(model_path).name,
        "model_bytes": len(model),
        "model_sha256": sha256(model),
        "packed_input_bytes": samples.nbytes,
        "packed_input_sha256": sha256(samples.tobytes()),
        "training_data_sha256": sha256(
            np.ascontiguousarray(iris.data, dtype="<f8").tobytes()),
        "training_target_sha256": sha256(
            np.ascontiguousarray(target, dtype="<i4").tobytes()),
        "invalid_input_file": Path(invalid_path).name,
        "invalid_input_bytes": len(invalid),
        "invalid_input_sha256": sha256(invalid),
    }
    write_json(hashes_path, hashes)
    print(json.dumps(hashes, sort_keys=True))


if __name__ == "__main__":
    main()
