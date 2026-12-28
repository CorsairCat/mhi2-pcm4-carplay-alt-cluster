/*
 * PCM4 app framework core. GPL-3.0-only.
 */
package local.pcm4;

import java.io.ByteArrayOutputStream;
import java.util.zip.CRC32;
import java.util.zip.Deflater;

/** A plain one-colour PNG (8-bit RGB), drawn at run time: the app page background. */
final class Pcm4acAppsPng {
    private Pcm4acAppsPng() { }

    static byte[] solid(int w, int h, int rgb) {
        byte[] raw = new byte[h * (1 + 3 * w)];
        for (int y = 0; y < h; y++) {
            int at = y * (1 + 3 * w);
            raw[at] = 0;
            for (int x = 0; x < w; x++) {
                raw[at + 1 + 3 * x] = (byte)(rgb >> 16);
                raw[at + 2 + 3 * x] = (byte)(rgb >> 8);
                raw[at + 3 + 3 * x] = (byte)rgb;
            }
        }
        Deflater d = new Deflater(9);
        d.setInput(raw);
        d.finish();
        ByteArrayOutputStream z = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        while (!d.finished()) {
            int n = d.deflate(buffer);
            z.write(buffer, 0, n);
        }
        d.end();
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write(0x89); out.write('P'); out.write('N'); out.write('G');
        out.write(0x0D); out.write(0x0A); out.write(0x1A); out.write(0x0A);
        byte[] ihdr = { 0, 0, 0, 0, 0, 0, 0, 0, 8, 2, 0, 0, 0 };
        int32(ihdr, 0, w);
        int32(ihdr, 4, h);
        chunk(out, "IHDR", ihdr);
        chunk(out, "IDAT", z.toByteArray());
        chunk(out, "IEND", new byte[0]);
        return out.toByteArray();
    }

    private static void int32(byte[] b, int at, int v) {
        b[at] = (byte)(v >>> 24); b[at + 1] = (byte)(v >>> 16); b[at + 2] = (byte)(v >>> 8); b[at + 3] = (byte)v;
    }

    private static void chunk(ByteArrayOutputStream out, String type, byte[] data) {
        byte[] head = new byte[8];
        int32(head, 0, data.length);
        for (int i = 0; i < 4; i++) head[4 + i] = (byte)type.charAt(i);
        out.write(head, 0, 8);
        out.write(data, 0, data.length);
        CRC32 crc = new CRC32();
        crc.update(head, 4, 4);
        crc.update(data, 0, data.length);
        byte[] c = new byte[4];
        int32(c, 0, (int)crc.getValue());
        out.write(c, 0, 4);
    }
}
