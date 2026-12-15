"""The Operator Spec: model and checks (model) and the GUI vocabulary (vocabulary)."""
from . import model, vocabulary
from .model import *  # noqa: F401,F403
from .vocabulary import *  # noqa: F401,F403

__all__ = sorted({n for m in (model, vocabulary) for n in vars(m) if not n.startswith("_")} - {"model", "vocabulary"})
