// SPDX-License-Identifier: GPL-3.0-only
package org.prismlauncher.lan;

import java.lang.instrument.ClassFileTransformer;
import java.lang.instrument.Instrumentation;
import java.security.ProtectionDomain;

/** Applies the local server's online-mode setting when Minecraft loads it. */
public final class LanAgent implements ClassFileTransformer {
    public static void premain(String arguments, Instrumentation instrumentation) {
        instrumentation.addTransformer(new LanAgent());
        System.out.println("[Svin LAN] Offline mode requested for the integrated server.");
    }

    @Override
    public byte[] transform(ClassLoader loader, String name, Class<?> redefining,
                            ProtectionDomain domain, byte[] bytes) {
        if (redefining != null || name == null || !IntegratedServerPatch.hasStartupMarker(bytes))
            return null;

        try {
            IntegratedServerPatch.Change change = IntegratedServerPatch.find(bytes);
            if (change == null) {
                System.err.println("[Svin LAN] Unsupported integrated server initialization: " + name);
                return null;
            }
            if (bytes[change.booleanOffset] == 3) {
                System.out.println("[Svin LAN] Integrated server already uses offline mode.");
                return null;
            }
            byte[] patched = bytes.clone();
            patched[change.booleanOffset] = 3; // iconst_0
            System.out.println("[Svin LAN] Integrated server online-mode=false (" + name + ").");
            return patched;
        } catch (Exception e) {
            System.err.println("[Svin LAN] Could not inspect integrated server: " + e);
            return null;
        }
    }
}
