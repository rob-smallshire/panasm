PANASM @VERSION@: an assembler for the NS32000 family, for Panos

TO INSTALL IT on a hard disc, with this floppy in drive 0:

   dfs::0.install

That puts the program in $.PanosLib, so that you can type panasm in any
directory, and the examples in $.panasm, which becomes the current one.
Without a hard disc, type dfs::0.panasm instead of panasm.

TO MAKE A PROGRAM FOR PANOS, as greet-s here shows:

   panasm +aof +o greet.aof greet.s
   link greet c,pas
   greet

panasm reads greet-s and writes the object greet-aof. Acorn's linker
makes that into the program greet-rif.

TO MAKE A PROGRAM FOR PANDORA, a flat binary such as hello-s:

   panasm +v +o hello hello.s

+v shows the load and execution addresses. Note them, as Panos doesn't
keep them with the file. The program won't run under Panos.

NAMES AND OPTIONS. Type + for the - of an option, and .s and .aof for
-s and -aof in names, or Panos takes them for options of its own. For
any other type, such as -bin, use - and put quotes round all of it:

   panasm "-aof -o greet-aof greet-s"

  +o NAME          the file to write; always needed
  +aof             make an object, for link
  +load 0x1000     the load address, if the source has no .org
  +cpu NAME        the processor, such as 32032; the 32016 if not given
  +module NAME     the object's name; the source's if not given
  +I adfs::0.$.x.  look for .include files here too; end it with a dot
  +DNAME=VALUE     define a symbol
  +no-errata       don't warn about faults in the chips
  +werror          treat warnings as errors
  +v               say how much memory it took, and the addresses

An error gives the file, the line and the column. Nothing is written
if there are any.

SPEED. On a 6 MHz 32016 it takes about 8 seconds to load, and then
a minute for each 25 KB of source.

ON THIS DISC
  panasm-rif   the program          greet-s      an example for Panos
  install-cmd  copies it all        hello-s      two examples
  readme-txt   this file            count-s        for Pandora
  licence-txt  the licences         pan-inc      Pandora's calls, which
                                      install names pandora-inc

The assembly language is National Semiconductor's. The manual is at
https://rob-smallshire.github.io/panasm/
