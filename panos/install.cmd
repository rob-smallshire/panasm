$ .key Dir[adfs::0.$.panasm],Lib[adfs::0.$.PanosLib]
$ . Copy panasm from the floppy in drive 0 to a hard disc.
$ .    dfs::0.install                          the examples go to adfs::0.$.panasm
$ .    dfs::0.install -dir adfs::0.$.work.asm  or to another directory
$ copy dfs::0.panasm-rif -to <Lib>.panasm-rif -force
$ create -dir <Dir>
$ copy dfs::0.readme-txt,dfs::0.licence-txt -to <Dir> -force
$ copy dfs::0.hello-s,dfs::0.count-s,dfs::0.greet-s -to <Dir> -force
$ copy dfs::0.pan-inc -to <Dir>.pandora-inc -force
$ set dir <Dir>
$ .echo panasm is installed. Its examples are in <Dir>, now the current directory.
