#
#		Downloads the first part of each of the SPC700's single step test files
#		(https://github.com/SingleStepTests/spc700, v1 : 256 opcodes) : the first BYTES of each,
#		about 100 tests a file. Each becomes a line of a text file the harness reads :
#
#		name|pc a x y sp psw|address value ...|pc a x y sp psw|address value ...|cycles
#
import json,os,sys,urllib.request
BYTES = 100000
URL = "https://raw.githubusercontent.com/SingleStepTests/spc700/{0}/v1/{1:02x}.json"
out = sys.argv[1]
os.makedirs(out,exist_ok = True)
def state(s):
	return " ".join(str(s[k]) for k in ("pc","a","x","y","sp","psw")) + "|" + " ".join("%d %d" % (a,v) for a,v in s["ram"])
for op in range(256):
	target = os.path.join(out,"%02x.txt" % op)
	if os.path.exists(target): continue
	request = urllib.request.Request(URL.format(sys.argv[2],op),headers = { "Range":"bytes=0-%d" % (BYTES - 1) })
	text = urllib.request.urlopen(request).read().decode()
	lines,decoder,at = [],json.JSONDecoder(),text.index("{")
	while at >= 0:
		try: t,at = decoder.raw_decode(text,at)
		except json.JSONDecodeError: break
		lines.append("%s|%s|%s|%d" % (t["name"],state(t["initial"]),state(t["final"]),len(t["cycles"])))
		at = text.find("{",at)
	open(target,"w").write("\n".join(lines) + "\n")
