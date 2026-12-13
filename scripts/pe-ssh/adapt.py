from pathlib import Path
s=Path("upstream.go").read_text(encoding="utf-8-sig")
def swap(start,end,value):
 global s
 i=s.index(start)
 j=s.index(end,i)
 s=s[:i]+value+s[j:]
swap('emptyOK   =','\n)', '')
swap('openAuth :=','cfg :=', '''kr := &keyring{path:*authKeyF}
 if kr.reload()!=1 {log.Fatal("Expected one public key")}
 ''')
swap("NoClientAuth:", "AuthLogCallback:", '''PublicKeyCallback: func(meta ssh.ConnMetadata, key ssh.PublicKey)(*ssh.Permissions,error){
 if meta.User()=="LocalUser" && kr.match(key.Marshal()){return &ssh.Permissions{},nil}
 return nil,fmt.Errorf("public key required")
 },
 ''')
swap('if openAuth {','log.Printf("pe-sshd','')
s=s.replace("AMD64","ARM64").replace('go handleConn(c, cfg)','if c.RemoteAddr().(*net.TCPAddr).IP.String()!="169.254.3.4"{c.Close();continue}\n go handleConn(c,cfg)').replace('net.Listen("tcp",','net.Listen("tcp4",')
Path("pe52.go").write_text(s,encoding="utf8")
