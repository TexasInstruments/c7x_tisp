"""
TISP Multiplexer model: the Multiplexer node reference.
"""

import numpy as np


class Multiplexer:
    """Model of the Multiplexer node: several inputs of the same layout, one of them routed to the output.

    One exec() call takes one array per input, in the node's layout: [num_samples, channels] when
    is_interleaved, else [channels, num_samples], and returns the selected input. set_src_index() changes the
    selected input; an out-of-range index is ignored and the previous selection stays, as in the node.
    """

    def __init__(self, *, is_interleaved, num_inputs, current_idx=0, **_):
        self.is_interleaved = bool(is_interleaved)
        self.numInputs = int(num_inputs)
        # An out-of-range initial index selects input 0
        self.currentIdx = int(current_idx) if 0 <= int(current_idx) < self.numInputs else 0

    def set_src_index(self, idx):
        """Select the routed input; returns False (selection unchanged) when idx is out of range."""
        idx = int(idx)
        if 0 <= idx < self.numInputs:
            self.currentIdx = idx
            return True
        return False

    def exec(self, *inputs):
        return np.asarray(inputs[self.currentIdx]).copy()
