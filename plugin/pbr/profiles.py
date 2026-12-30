"""PBR build-time tuning. Menu order is part of the KMAT ABI, not alphabetical."""
from dataclasses import dataclass

@dataclass(frozen=True)
class Surface:
    map_mip: float
    lift: float = .25
    indoor_trim: float = 0
    metal: float = 1
    gloss: float = 1
    probe_bias: float = 0
    emission: float = 1
    gold_env_gain: float = 0
    masked_lod_cut: float = 0  # rt03 gold or rt02 silver, before the footprint floor

# KMAT order. Original F0, gloss, direction and ramp; no synthetic metal profile.
rt03 = Surface(1.0, masked_lod_cut=.20, gold_env_gain=.05)
rt01 = Surface(1.0)
main = Surface(1.0)
rt02 = Surface(1.0, masked_lod_cut=.10)
skins = (rt03, rt01, main, rt02)
optic = Surface(.85, lift=0, emission=1.60)

