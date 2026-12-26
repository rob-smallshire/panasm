$ .key Dir[adfs::0.$.panasm],Lib[adfs::0.$.PanosLib],From[@FROM@]
$ . Copy panasm from its floppy to a hard disc, and the examples to adfs::0.$.panasm:
$ .    @FROM@.install
$ . or the examples to another directory:
$ .    @FROM@.install -dir adfs::0.$.work.asm
$ . or with the floppy in drive 1:
$ .    @FROM1@.install -from @FROM1@
$ copy <From>.panasm-rif -to <Lib>.panasm-rif -force
$ create -dir <Dir>
$ copy <From>.readme-txt,<From>.licence-txt -to <Dir> -force
$ copy <From>.hello-s,<From>.count-s,<From>.greet-s -to <Dir> -force
$ copy <From>.@INC@ -to <Dir>.pandora-inc -force
$ set dir <Dir>
$ .echo panasm is installed. Its examples are in <Dir>, now the current directory.
