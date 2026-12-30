// Spec: example-android. Behaviour changes go through it.
package org.ngen.example;

import org.libsdl.app.SDLActivity;

/** Hosts the example: SDL's activity, loading only libmain.so because SDL is linked statically into it. */
public class ExampleActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"main"};
    }
}
