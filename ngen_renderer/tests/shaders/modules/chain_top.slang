// Spec: material-build. Behaviour changes go through it.
// The module the helper's build test compiles: it imports chain_mid (which imports chain_leaf) and includes
// chain_included.slangh, so touching any of them must rebuild it.
import chain_mid;

#include "chain_included.slangh"

public int chainTop() { return chainMid() + kChainIncluded; }
