# Logic and comparison

[Module User Guide](README.md) › Logic and comparison

Modules that compare values or combine them with logical and bitwise operators.

| Module | Function |
| --- | --- |
| [Binary Logic Gate](binary_logic_gate.md) | Applies a bitwise operator (AND, OR or XOR, selected by opType) to every pair of elements of two same-shape unsigned integer inputs (uint8, uint16, uint32 or uint64) and writes the result. |
| [Bitwise AND Const](bitwise_and_const.md) | ANDs every element of an unsigned integer signal with one constant mask. |
| [Logical Comparator](logical_comparator.md) | Compares two same-shape inputs element by element with a relational operator and outputs 1 where it holds and 0 elsewhere. |
| [Logical Not](logical_not.md) | Element-wise logical NOT: 1 where the input is zero, otherwise 0, in the input's data type. |
| [Non-Zero Check](non_zero_check.md) | Logical ALL / ANY non-zero reduction of the two-dimensional input to one row of flags. |
| [Threshold Detector](threshold_detector.md) | Compares every input element with a scalar threshold (== != < <= > >=) and outputs 1 where it holds, 0 elsewhere, as the unsigned integer type of the input's size. |
