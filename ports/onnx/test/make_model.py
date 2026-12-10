#!/usr/bin/env python3
"""Writes a two-node ONNX model, Y = Relu(A + B) on float tensors of shape [1, 4], with the Python
standard library only. ports/onnx/test/ortcheck.c loads it with ONNX Runtime and checks the answer.

No `onnx` package is used (none is installed, and none may be added): the file format is plain
protocol buffers, and the few messages needed here are written by hand from onnx.proto3
(ModelProto, GraphProto, NodeProto, ValueInfoProto, TypeProto.Tensor, TensorShapeProto,
OperatorSetIdProto). The field numbers are the ones in that file.

    python3 make_model.py out.onnx
"""
import struct
import sys

IR_VERSION = 8          # ONNX IR version 8 (opsets up to 17); ONNX Runtime 1.32 reads it
OPSET = 13              # Add and Relu are both defined at 13
FLOAT = 1               # TensorProto.DataType.FLOAT
SHAPE = (1, 4)


def varint(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def field_varint(num, value):
    return varint(num << 3) + varint(value)


def field_bytes(num, payload):
    return varint(num << 3 | 2) + varint(len(payload)) + payload


def field_str(num, text):
    return field_bytes(num, text.encode("ascii"))


def node(op, inputs, outputs, name):
    body = b"".join(field_str(1, i) for i in inputs) + b"".join(field_str(2, o) for o in outputs)
    return field_bytes(1, body + field_str(3, name) + field_str(4, op))


def value_info(num, name):
    dims = b"".join(field_bytes(1, field_varint(1, d)) for d in SHAPE)      # Dimension.dim_value
    tensor = field_varint(1, FLOAT) + field_bytes(2, dims)                  # elem_type, shape
    return field_bytes(num, field_str(1, name) + field_bytes(2, field_bytes(1, tensor)))


def model():
    graph = (node("Add", ["A", "B"], ["S"], "add") + node("Relu", ["S"], ["Y"], "relu")
             + field_str(2, "add_relu")
             + value_info(11, "A") + value_info(11, "B") + value_info(12, "Y"))
    opset = field_str(1, "") + field_varint(2, OPSET)
    return (field_varint(1, IR_VERSION) + field_str(2, "wfs") + field_bytes(7, graph)
            + field_bytes(8, opset))


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    with open(argv[1], "wb") as f:
        f.write(model())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
