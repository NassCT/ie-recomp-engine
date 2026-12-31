package io.github.nassct.ierecomp;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.List;

/** PcLink against the PC played by tools/tests/test_android.py: arguments port, certificate SHA-256. */
public final class AndroidPcLinkTest {
    private static final String SECRET = "00112233445566778899AABBCCDDEEFF";
    private static int failures;

    private static void check(boolean ok, String what) {
        if (ok) return;
        failures++;
        System.out.println("FAIL: " + what);
    }

    private static String code(String port, String addresses, String certificate, String secret) {
        return "IERECOMP:1:" + port + ":" + addresses + ":" + certificate + ":" + secret;
    }

    private static Exception listing(String code) {
        try {
            PcLink.parse(code).list();
            return null;
        } catch (Exception ex) {
            return ex;
        }
    }

    public static void main(String[] args) throws Exception {
        String port = args[0];
        String certificate = args[1];

        // The second address answers: the first one is another network's.
        PcLink pc = PcLink.parse(code(port, "127.0.0.9+127.0.0.1", certificate, SECRET));
        List<PcLink.Item> items = pc.list();
        check(items.size() == 1 && items.get(0).title.equals("Inazuma Eleven"), "one module offered");
        check(items.get(0).engineVersion.equals("0.1.64") && items.get(0).signer.equals("ab12"), "its version and key");
        final long[] seen = new long[2];
        ByteArrayOutputStream all = new ByteArrayOutputStream();
        try (InputStream in = pc.download(items.get(0), new PcLink.Progress() {
            @Override
            public void at(long received, long size) {
                seen[0] = received;
                seen[1] = size;
            }
        })) {
            byte[] block = new byte[1000];
            int n;
            while ((n = in.read(block)) > 0) all.write(block, 0, n);
        }
        boolean same = all.size() == 100000;
        for (int i = 0; same && i < all.size(); i++) same = (all.toByteArray()[i] & 0xFF) == i % 251;
        check(same, "the module arrives whole");
        check(seen[0] == 100000 && seen[1] == 100000, "the progress reaches the end");

        PcLink cancelled = PcLink.parse(code(port, "127.0.0.1", certificate, SECRET));
        cancelled.cancel();
        try {
            cancelled.list();
            check(false, "cancelled transfer must not start a connection");
        } catch (IOException expected) {
            check(expected.getMessage().contains("cancelled"), "cancelled without contacting PC");
        }
        pc.installed(items.get(0)); // the test looks at what the PC heard
        // The PC goes away: said as such, whatever the kind of error underneath.
        for (String file : new String[]{"cut.iemod", "gone.iemod"}) {
            PcLink.Item item = new PcLink.Item(file, "", 0, "", "", "");
            try (InputStream in = pc.download(item, null)) {
                byte[] block = new byte[1000];
                while (in.read(block) > 0) { }
                check(false, "a stream cut short is an error: " + file);
            } catch (PcLink.LostException expected) {
                // as wanted
            }
        }

        check(listing(code(port, "127.0.0.1", certificate, SECRET.replace('0', '1')))
                instanceof PcLink.RefusedException, "a wrong secret is refused");
        String other = (certificate.charAt(0) == '0' ? '1' : '0') + certificate.substring(1);
        check(listing(code(port, "127.0.0.1", other, SECRET))
                instanceof PcLink.UnreachableException, "another certificate is not the PC");
        for (String bad : new String[]{null, "", "https://example.org/",
                code(port, "8.8.8.8", certificate, SECRET), code(port, "192.168.1.300", certificate, SECRET),
                code("70000", "127.0.0.1", certificate, SECRET),
                code(port, "127.0.0.1", certificate, SECRET).replace("IERECOMP:1", "IERECOMP:2")}) {
            check(listing(bad) instanceof PcLink.BadCodeException, "refused code: " + bad);
        }
        for (String list : new String[]{"", "[]", "{}", "{\"modules\":[{\"file\":\"../x.iemod\"}]}",
                "{\"modules\":[{\"file\":\"ie1.zip\"}]}"}) {
            try {
                PcLink.parseList(list);
                check(false, "refused list: " + list);
            } catch (IOException expected) {
                // as wanted
            }
        }
        System.out.println(failures == 0 ? "ok" : failures + " failure(s)");
        System.exit(failures == 0 ? 0 : 1);
    }
}
