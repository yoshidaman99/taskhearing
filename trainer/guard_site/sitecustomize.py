# Put on PYTHONPATH for programs the training worker starts (the llama.cpp converter), so they get
# the same no-network guard. See trainer/netguard.py.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import netguard  # noqa: E402,F401
