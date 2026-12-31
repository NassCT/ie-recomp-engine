package io.github.nassct.ierecomp;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** Synthetic container headers and a game-free, dummy kit test. No game data
 * and no device-native library is executed by this JVM. */
public final class Android3dsPreparationTest {
    private static void check(boolean yes, String message) { if (!yes) throw new AssertionError(message); }
    private static void le32(byte[] data, int at, int value) { ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN).putInt(at,value); }
    private static void le64(byte[] data, int at, long value) { ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN).putLong(at,value); }
    private static void be32(byte[] data, int at, int value) { ByteBuffer.wrap(data).order(ByteOrder.BIG_ENDIAN).putInt(at,value); }
    private static void ascii(byte[] data,int at,String value) {
        byte[] bytes = value.getBytes(StandardCharsets.US_ASCII);
        System.arraycopy(bytes,0,data,at,bytes.length);
    }
    private static byte[] ncch(long id, String code) {
        byte[] b = new byte[PrepareKit.HEAD];
        ascii(b,0x100,"NCCH"); le64(b,0x118,id); ascii(b,0x150,"CTR-P-" + code); b[0x18F] = 4;
        return b;
    }
    private static byte[] ncsd(byte[] ncch) {
        byte[] b = new byte[0x4000 + ncch.length];
        ascii(b,0x100,"NCSD"); le32(b,0x120,0x20); le32(b,0x124,1);
        System.arraycopy(ncch,0,b,0x4000,ncch.length);
        return b;
    }
    private static byte[] cia(byte[] ncch) {
        int tmd = 0x2040, content = tmd + 0x1000, record = tmd + 4 + 0x7C + 0xC4 + 64 * 0x24;
        byte[] b = new byte[content + ncch.length];
        le32(b,0,0x2020); le32(b,16,0x1000); be32(b,tmd,0x10005); be32(b,record+12,ncch.length);
        System.arraycopy(ncch,0,b,content,ncch.length);
        return b;
    }
    private static String code(byte[] bytes) throws Exception { return PrepareKit.codeOf(new ByteArrayInputStream(bytes)); }
    private static byte[] head(byte[] bytes) throws Exception { return PrepareKit.readHead(new ByteArrayInputStream(bytes)); }
    private static void item(ZipOutputStream zip,String name,String value) throws Exception {
        zip.putNextEntry(new ZipEntry(name)); zip.write(value.getBytes(StandardCharsets.UTF_8)); zip.closeEntry();
    }
    private static void kit(File file,boolean with3ds,boolean library3ds) throws Exception {
        try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(file))) {
            item(zip,"kit.txt","IE Recomp\n");
            // Deliberately dummy libraries, never loaded by the fixture.
            item(zip,"libie_compiler.so","dummy DS compiler");
            item(zip,"packs/ie1/dumps.tsv","00\tYEEF\tie1\n");
            if (with3ds) {
                item(zip,"packs/ie3_eur/dumps.tsv","00040000000F7F00\tAXGP\tie3ogre\n");
                item(zip,"packs/ie3_eur/module-ie3ogre.json","{\"format_version\":1,\"abi_version\":3,\"host_only\":true," +
                    "\"engine_version\":\"0.1.0\",\"sdl_version\":\"3.4.18\",\"abi\":\"arm64-v8a\",\"module_id\":\"ie3ogre\"," +
                    "\"game_id\":\"ie3_eur\",\"game_code\":\"AXGP\",\"region\":\"EU\",\"languages\":[\"en\",\"fr\",\"de\"]," +
                    "\"title\":\"Synthetic\",\"library\":\"libie3_eur.so\",\"library_sha256\":\"{library_sha256}\"," +
                    "\"pak\":\"\",\"pak_sha256\":\"\",\"engine\":\"3ds\",\"cartridge_sha256\":\"{cartridge_sha256}\"}");
            }
            if (library3ds) item(zip,"libie3_prepare.so","dummy Rust front end");
        }
    }
    private static PrepareKit install(File root,File file) throws Exception {
        PrepareKit kit = new PrepareKit(root,ModuleStore.sha256File(file));
        try (FileInputStream in = new FileInputStream(file)) { kit.install(in); }
        return kit;
    }
    public static void main(String[] args) throws Exception {
        File root = new File(args[0]);
        byte[] ogre = ncch(0x00040000000F7F00L,"AXGP");
        check("AXGP".equals(code(ogre)),"bare NCCH");
        check("AXGP".equals(code(ncsd(ogre))),"NCSD partition");
        check("AXGP".equals(code(cia(ogre))),"decrypted CIA content");
        String[] codes = { "AXGP","AXGZ","AXBP","AXBZ","AXSP","AXSZ" };
        long[] ids = { 0x00040000000F7F00L, 0x00040000000F8000L, 0x00040000000F7B00L,
                      0x00040000000F7C00L, 0x00040000000F7D00L, 0x00040000000F7E00L };
        for (int i = 0; i < codes.length; i++) check(codes[i].equals(code(ncch(ids[i],codes[i]))),"edition " + codes[i]);
        check(code(ncch(ids[0],codes[1])) == null,"program/product must match");
        byte[] encrypted = ogre.clone(); encrypted[0x18F] = 0;
        check(code(encrypted) == null,"encrypted NCCH not accepted");
        byte[] encCia=cia(ogre); be32(encCia,0x2040 + 4 + 0x7C + 0xC4 + 64 * 0x24 + 4,1);
        check(code(encCia) == null,"encrypted CIA not accepted");
        byte[] huge = ncsd(ogre); le32(huge,0x120,0x7fffffff);
        check(code(huge) == null,"bounded header scan");
        check(code(new byte[10]) == null,"short document");
        byte[] ds=new byte[PrepareKit.HEAD]; ascii(ds,0x0C,"YEEF"); ds[0x15C]=0x56; ds[0x15D]=(byte)0xcf;
        check("YEEF".equals(code(ds)),"DS code still works");
        check(PrepareKit.kindOf(head(ncsd(ogre))) == PrepareKit.Kind.CARTRIDGE,"3DS is a cartridge");
        File old = new File(root,"ds.iekit"); kit(old,false,false);
        PrepareKit dsKit = install(root,old);
        check(dsKit.isInstalled() && !dsKit.has3ds() && dsKit.gameOf(head(ogre)) == null,"DS-only kit stays DS-only");
        check("ie1".equals(dsKit.gameOf(ds)),"DS pack unchanged");
        File combined = new File(root,"combined.iekit"); kit(combined,true,true);
        PrepareKit newKit = install(root,combined);
        check(newKit.has3ds() && "ie3_eur".equals(newKit.gameOf(head(ncsd(ogre)))),"combined 3DS pack");
        check("ie1".equals(newKit.gameOf(ds)),"combined still prepares DS");
        check(new PhonePreparer(root,newKit,"0.1.65","arm64-v8a").run("ie3_eur",-1,1,null).code == PhonePreparer.WRONG_KIT,
                "DS-only host refuses 3DS even with extension");
        check(new PhonePreparer(root,newKit,"0.1.65","arm64-v8a","9.9.9").run("ie3_eur",-1,1,null).code == PhonePreparer.WRONG_KIT,
                "3DS engine version checked before loading libraries");
        File broken = new File(root,"broken.iekit"); kit(broken,true,false);
        boolean refused=false;
        try { install(root,broken); } catch (java.io.IOException expected) { refused=true; }
        check(refused,"incomplete pinned extension refused");
        System.out.println("ok");
    }
}
