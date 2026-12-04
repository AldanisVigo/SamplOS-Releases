#!/usr/bin/env python3
"""Export Deezer's v1.4.0 four-stem checkpoint for the OpenSampl worker."""

import argparse
from pathlib import Path

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper
import tensorflow as tf

STEMS = ("vocals", "drums", "bass", "other")


def export_model(checkpoint, stem, stem_index, destination):
    nodes = []
    tensors = []

    def op(kind, inputs, **attributes):
        output = f"{kind}_{len(nodes)}"
        nodes.append(helper.make_node(kind, inputs, [output], **attributes))
        return output

    def tensor(layer, parameter, index, transpose=False):
        name = layer if index == 0 else f"{layer}_{index}"
        key = f"{name}/{parameter}"
        values = checkpoint.get_tensor(key)
        if transpose:
            values = values.transpose(3, 2, 0, 1)
        tensors.append(numpy_helper.from_array(np.asarray(values, dtype=np.float32), key))
        return key

    def convolution(source, layer, index, kind, **attributes):
        return op(kind, [
            source,
            tensor(layer, "kernel", index, transpose=True),
            tensor(layer, "bias", index),
        ], **attributes)

    def batch_norm(source, index):
        return op("BatchNormalization", [source] + [
            tensor("batch_normalization", parameter, index)
            for parameter in ("gamma", "beta", "moving_mean", "moving_variance")
        ], epsilon=0.001)

    raw = []
    x = "magnitude"
    for depth in range(6):
        x = convolution(x, "conv2d", stem_index * 7 + depth, "Conv",
                        strides=[2, 2], auto_pad="SAME_UPPER")
        raw.append(x)
        if depth < 5:
            x = op("Elu", [batch_norm(x, stem_index * 12 + depth)])

    for depth in range(6):
        x = convolution(x, "conv2d_transpose", stem_index * 6 + depth,
                        "ConvTranspose", strides=[2, 2], pads=[1, 1, 2, 2])
        x = batch_norm(op("Elu", [x]), stem_index * 12 + 6 + depth)
        if depth < 5:
            x = op("Concat", [raw[4 - depth], x], axis=1)

    x = convolution(x, "conv2d", stem_index * 7 + 6, "Conv",
                    dilations=[2, 2], pads=[3, 3, 3, 3])
    nodes.append(helper.make_node("Sigmoid", [x], ["mask"]))

    shape = [1, 2, 256, 1024]
    graph = helper.make_graph(nodes, f"spleeter_{stem}", [
        helper.make_tensor_value_info("magnitude", TensorProto.FLOAT, shape)
    ], [
        helper.make_tensor_value_info("mask", TensorProto.FLOAT, shape)
    ], tensors)
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)],
                              producer_name="OpenSamplOS", ir_version=8)
    onnx.checker.check_model(model)
    onnx.save(model, destination / f"{stem}.onnx")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkpoint", type=Path, help="TensorFlow checkpoint prefix, e.g. 4stems/model")
    parser.add_argument("output", type=Path)
    options = parser.parse_args()
    checkpoint = tf.train.load_checkpoint(str(options.checkpoint))
    options.output.mkdir(parents=True, exist_ok=True)
    for index, stem in enumerate(STEMS):
        export_model(checkpoint, stem, index, options.output)


if __name__ == "__main__":
    main()
