// Spec: material-build. Behaviour changes go through it.
// An imported module of chain_top, importing chain_leaf in turn.
module chain_mid;

import chain_leaf;

public int chainMid() { return chainLeaf() + 1; }
