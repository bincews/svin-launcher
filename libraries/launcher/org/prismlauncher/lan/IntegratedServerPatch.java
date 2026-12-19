// SPDX-License-Identifier: GPL-3.0-only
package org.prismlauncher.lan;

import java.io.ByteArrayInputStream;
import java.io.DataInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Minecraft's integrated server has initialized online mode immediately after its
 * startup log since LAN worlds were introduced. Match that instruction sequence
 * independent of class/method names in obfuscated and remapped clients.
 * The replacement has identical bytecode length, stack effect and verification
 * frames. Do not edit the game JAR, login handlers or session service.
 */
final class IntegratedServerPatch {
    private static final String STARTUP = "Starting integrated minecraft server version";
    private static final byte[] MARKER = STARTUP.getBytes(StandardCharsets.US_ASCII);
    private static final String SERVER = "net/minecraft/server/MinecraftServer";

    static final class Change {
        final int booleanOffset;
        final String method;
        final String setter;

        Change(int booleanOffset, String method, String setter) {
            this.booleanOffset = booleanOffset;
            this.method = method;
            this.setter = setter;
        }
    }

    private static final class ConstantPool {
        final String[] text;
        final int[] tag;
        final int[] first;
        final int[] second;

        ConstantPool(DataInputStream in) throws IOException {
            int count = in.readUnsignedShort();
            text = new String[count];
            tag = new int[count];
            first = new int[count];
            second = new int[count];
            for (int i = 1; i < count; i++) {
                tag[i] = in.readUnsignedByte();
                switch (tag[i]) {
                    case 1:
                        text[i] = in.readUTF();
                        break;
                    case 3: case 4:
                        in.readInt();
                        break;
                    case 5: case 6:
                        in.readLong();
                        i++;
                        break;
                    case 7: case 8: case 16: case 19: case 20:
                        first[i] = in.readUnsignedShort();
                        break;
                    case 9: case 10: case 11: case 12: case 17: case 18:
                        first[i] = in.readUnsignedShort();
                        second[i] = in.readUnsignedShort();
                        break;
                    case 15:
                        in.readUnsignedByte();
                        in.readUnsignedShort();
                        break;
                    default:
                        throw new IOException("Unknown constant pool tag " + tag[i]);
                }
            }
        }

        String className(int index) {
            return text[first[index]];
        }

        String methodName(int index) {
            return text[first[second[index]]];
        }

        String methodDescriptor(int index) {
            return text[second[second[index]]];
        }
    }

    static boolean hasStartupMarker(byte[] bytes) {
        for (int i = 0; i <= bytes.length - MARKER.length; i++) {
            if (bytes[i] != MARKER[0])
                continue;
            int j = 1;
            while (j < MARKER.length && bytes[i + j] == MARKER[j])
                j++;
            if (j == MARKER.length)
                return true;
        }
        return false;
    }

    static Change find(byte[] bytes) throws IOException {
        DataInputStream in = new DataInputStream(new ByteArrayInputStream(bytes));
        if (in.readInt() != 0xcafebabe)
            return null;
        in.readInt(); // classfile version
        ConstantPool cp = new ConstantPool(in);
        in.readUnsignedShort(); // access flags
        String owner = cp.className(in.readUnsignedShort());
        int parent = in.readUnsignedShort();
        if (parent == 0 || !SERVER.equals(cp.className(parent)))
            return null;
        skip(in, 2 * in.readUnsignedShort()); // interfaces
        int fields = in.readUnsignedShort();
        for (int i = 0; i < fields; i++) {
            skip(in, 6);
            skipAttributes(in);
        }

        Change found = null;
        int methods = in.readUnsignedShort();
        for (int i = 0; i < methods; i++) {
            int access = in.readUnsignedShort();
            String name = cp.text[in.readUnsignedShort()];
            String descriptor = cp.text[in.readUnsignedShort()];
            int attributes = in.readUnsignedShort();
            for (int j = 0; j < attributes; j++) {
                String attribute = cp.text[in.readUnsignedShort()];
                int length = in.readInt();
                if ((access & 8) == 0 && "()Z".equals(descriptor) && "Code".equals(attribute)) {
                    if (length < 8)
                        throw new IOException("Truncated Code attribute");
                    in.readInt(); // max stack and locals
                    int codeLength = in.readInt();
                    if (codeLength < 0 || codeLength > length - 8)
                        throw new IOException("Invalid code length");
                    int codeStart = bytes.length - in.available();
                    Change candidate = findInitialization(bytes, codeStart, codeLength, cp, owner, name);
                    if (candidate != null) {
                        if (found != null)
                            return null;
                        found = candidate;
                    }
                    skip(in, length - 8);
                } else {
                    skip(in, length);
                }
            }
        }
        return found;
    }

    private static Change findInitialization(byte[] code, int start, int length,
                                             ConstantPool cp, String owner, String method) {
        int end = start + length;
        boolean startupLog = false;
        for (int pos = start; pos < end;) {
            int opcode = code[pos] & 255;
            int size = prefixInstructionSize(opcode);
            if (size == 0 || pos + size > end)
                return null;
            if (opcode == 18 || opcode == 19) {
                int constant = opcode == 18 ? code[pos + 1] & 255 : unsignedShort(code, pos + 1);
                if (cp.tag[constant] == 8 && cp.text[cp.first[constant]].startsWith(STARTUP))
                    startupLog = true;
            }
            if (startupLog && (opcode == 182 || opcode == 185)) {
                int call = unsignedShort(code, pos + 1);
                if (cp.methodDescriptor(call).endsWith(")V")) {
                    // The statement immediately after the log is this.setOnlineMode(true/false).
                    int next = pos + size;
                    if (next + 5 > end || code[next] != 42
                        || (code[next + 1] != 3 && code[next + 1] != 4) || (code[next + 2] & 255) != 182)
                        return null;
                    int setter = unsignedShort(code, next + 3);
                    String target = cp.className(cp.first[setter]);
                    if (cp.tag[setter] != 10 || !(target.equals(owner) || target.equals(SERVER))
                        || !"(Z)V".equals(cp.methodDescriptor(setter)))
                        return null;
                    String setterName = cp.methodName(setter);
                    // Named clients also let us check the actual setter name. Obfuscated and
                    // intermediary clients use the same initialization sequence.
                    if (setterName.startsWith("set") && !setterName.equals("setUsesAuthentication")
                        && !setterName.equals("setOnlineMode"))
                        return null;
                    return new Change(next + 1, method, setterName);
                }
            }
            pos += size;
        }
        return null;
    }

    /**
     * The startup log is in a straight-line prefix of the initialization method.
     * Stop on control flow or an unknown instruction rather than guessing.
     */
    private static int prefixInstructionSize(int opcode) {
        if (opcode <= 15 || (opcode >= 26 && opcode <= 45) ||
            (opcode >= 59 && opcode <= 78) || (opcode >= 87 && opcode <= 95))
            return 1;
        switch (opcode) {
            case 16: case 18: case 21: case 22: case 23: case 24: case 25:
            case 54: case 55: case 56: case 57: case 58:
                return 2;
            case 17: case 19: case 20: case 178: case 179: case 180: case 181:
            case 182: case 183: case 184: case 187: case 189: case 192: case 193:
                return 3;
            case 185: case 186:
                return 5;
            default:
                return 0;
        }
    }

    private static int unsignedShort(byte[] bytes, int offset) {
        return ((bytes[offset] & 255) << 8) | (bytes[offset + 1] & 255);
    }

    private static void skipAttributes(DataInputStream in) throws IOException {
        int count = in.readUnsignedShort();
        for (int i = 0; i < count; i++) {
            in.readUnsignedShort();
            skip(in, in.readInt());
        }
    }

    private static void skip(DataInputStream in, int bytes) throws IOException {
        if (bytes < 0 || in.skipBytes(bytes) != bytes)
            throw new IOException("Truncated class file");
    }
}
