from pathlib import Path
import gzip,sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import acmimg as a
p=Path(__file__).resolve().parent
image=Path(sys.argv[1]).read_bytes()
out=Path(sys.argv[2])
fat=a.Fat12(image)
kernel=fat.read_file('UIMAGE')
old=fat.read_file('URAMDISK')
assert a.sha256(kernel)=='b069a56c693b5e7a06ba4032606e8b302251259d3d3156f9013b22d4d5c343aa'
assert a.sha256(old)=='4b6264dc42db3bce9e9eb1b755b17be8047a140471857dddab5d733239c6fc3c'
assert a.parse_uimage(kernel,'kernel')['header_crc_ok']
template=a.parse_uimage(old,'R1 URAMDISK')
entries=a.parse_cpio(a.gunzip_first(template['payload']))
assert next(e['data'] for e in entries if e['name']=='init')==(p/'init-release').read_bytes()
assert next(e['data'] for e in entries if e['name']=='usb-poll-delay')==(out/'usb-poll-delay').read_bytes()
assert next(e['data'] for e in entries if e['name']=='bs7-stock-wrapper')==(p/'bs7-stock-wrapper').read_bytes()
new=[dict(e,data=(out/'bootstatus').read_bytes()) if e['name']=='bootstatus' else e for e in entries]
assert [e['name'] for e,n in zip(entries,new) if e!=n]==['bootstatus']
cpio=a.pack_cpio(new)
ramdisk=a.build_uimage(template,gzip.compress(cpio,compresslevel=9,mtime=0))
parsed=a.parse_uimage(ramdisk,'R1b')
assert parsed['header_crc_ok'] and a.parse_cpio(a.gunzip_first(parsed['payload']))==new
fat.replace_file('URAMDISK',ramdisk)
built=a.Fat12(fat.image)
assert built.read_file('UIMAGE')==kernel and built.read_file('URAMDISK')==ramdisk
assert a.sha256(bytes(fat.image))=='01f2ab79bf7dac48c118de90b2cba62ffcc6aa81d61616a9d0c34fbfb355d877'
assert built.image[:fat.fat_start]==image[:fat.fat_start] and len(built.image)==8388608
for name,data in [('UIMAGE',kernel),('URAMDISK',ramdisk),('candidate-nandc.img',bytes(fat.image)),('gate.cpio',cpio)]:
    (out/name).write_bytes(data)
    print(name,len(data),a.sha256(data))
print('FAT free bytes',sum(not built.fat_get(i) for i in range(2,built.num_clusters+2))*built.bps*built.spc)
