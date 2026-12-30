# Spec: build. Behaviour changes go through it.
# Stands in for an installed SDL3 in a test's project that builds nothing of SDL's, so configuring ngen there neither
# fetches nor builds SDL.
add_library(SDL3::SDL3 INTERFACE IMPORTED)
