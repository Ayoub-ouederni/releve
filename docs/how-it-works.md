# How a relief works

`virtax_host` has the memory of every running machine. The kernel reaches it
through pointers: the operations of open files (the worker's, the storage
server's, each machine's), and those of each machine's mapping. While one of
these points into the module, the module cannot go. This page says how they are
all made to point elsewhere, what is moved meanwhile, and why nobody can be left
behind.

The official modules are not patched, not rebuilt with an option, and not aware
of any of this. All the work is done by a second module, the relay
([`carry/`](../carry)), which is loaded for the half second a relief lasts.

## The steps

```
          machines, worker, storage                         what undoes it
          │
 before   └──► virtax_host 0.1.27

 adopt    └──► relay ──► 0.1.27                             leave
 rename   └──► relay ──► 0.1.27 (now virtax_host_old)       unrename
 load     └──► relay ──► 0.1.27      0.1.28 (virtax_host)   rmmod
 hand over└──► relay ──────────────► 0.1.28                 hand back
 probation      the new module is given the put-away order again,
                by its own ABI, before the worker's calls go on,
                and then asked what it holds: it may still refuse
 names          /dev nodes and device names change places   the same, back
 leave    └────────────────────────► 0.1.28
 unload         0.1.27 and the relay are gone
```

Each step has one that undoes it. A step refused, a signal, or an error in the
tool runs those in reverse, and the machines are on the module they had. If the
tool itself is killed, `releve recover` asks the relay where it was and ends the
relief: forward when the new module already has the machines, back when it does
not.

### 1. Adopt: everything goes by the relay ([`adopt.c`](../carry/adopt.c))

The relay finds the loaded module from an open file of its device, and its
functions and variables in the symbol table the kernel keeps for every module.
It then changes, while all of it is in use:

- the operations new opens get (`miscdevice.fops`);
- the operations of files already open (`file->f_op`), found through every
  task's descriptors and mappings, with the module reference each one stands
  for;
- the operations of every mapping (`vma->vm_ops`), under `mmap_lock` for
  **reading** only: a fault under way goes on.

It goes round until a whole round finds nothing and the module has no reference
left that was not accounted for. A file it cannot find (on its way over a
socket) would still be counted there, and the relief is refused.

The relay's own operations do one thing: enter a gate, call the same operation
of the module behind, leave the gate.

### 2. Prove: nobody went in another way ([`proof.c`](../carry/proof.c))

A task that read a hook just before it changed is inside the old module without
having passed a gate. Nobody counts those. So, before anything else is done:

1. `synchronize_rcu_tasks()` waits for every task to have been, once, somewhere
   it cannot still be about to call what it had read.
2. Every task of the system is looked at until it has been seen **once** with no
   return address into the module on its stack. A task not running is read as it
   lies, and the reading counts only if it did not run meanwhile. A running one
   is looked at by an interrupt on its own CPU; when that does not see where the
   task was, a kernel thread takes its place on that CPU for a moment and reads
   it. There is no `stop_machine`.
3. Any word that *could* be a return address counts as one. The kernel's
   unwinder is asked only to dismiss a leftover: on x86-64 for any task, since
   it says when it lost its way, on arm64 for one that sleeps.
4. The kernel's own tracers (function_graph, fprobes, kretprobes) take return
   addresses off the stack and keep them elsewhere: that is looked at too.
   [`tests/blocked.py`](../tests/blocked.py) stops a task inside the module with
   such a tracer on.

A task that came in *by* a gate leaves, on its own stack, a mark that is only
valid at that very address: it is what tells the two apart.

A program that spends nearly all its time in long system calls that never sleep
makes the first step last: tens of seconds were seen on x86-64 with one that
reads 32 MiB of random bytes at a time, alone on its processor. Removing an
ftrace or BPF hook waits in the same way. Machines run on meanwhile, by the
relay, with both gates open.

If someone stays, the relief is refused after 10 seconds, by name. The same
proof is made again at the end: for the old module, and for the relay, before
either is unloaded.

### 3. Rename and load: the same name ([`names.c`](../carry/names.c))

Two modules cannot have one name, and an upgrade that leaves `virtax_host_2`
behind breaks whatever looks for `/sys/module/virtax_host`. So the old one gives
its name up first. The new `.ko` is then loaded by a plain `insmod`. Its three
devices would collide with the old one's, so the relay, told by the kernel
before the module's first instruction runs, gives them passing names. They take
the real ones later, when the `/dev` nodes are exchanged in one step
(`RENAME_EXCHANGE`): `/dev/virtax-control` is never missing.

### 4. Hand over ([`state.c`](../carry/state.c))

There are two gates, for two kinds of visitor:

| gate | who | closed for |
|---|---|---|
| calls | the worker's and the storage server's ioctls, reads, writes | about half a millisecond, machines run meanwhile |
| faults | a machine's touch of a page not mapped yet | microseconds |

A gate is one 64-bit word: how many are inside, and a bit that says it is
closed. *Closed with nobody counted* is the proof that nobody is inside. Closing
gives up and reopens by itself after a bounded time. Then:

1. The calls' gate closes, at a moment no call is inside if there is one within
   a fifth of a second: a long call (a merge, a large layer given up) then holds
   up nobody else. Nothing more leaves for the put-away file, by a brake the
   module already has: after a write that failed it puts nothing away for a
   second, and it is told that one just did. What is on its way there is waited
   for, so that no page is between memory and disk. Then the put-away limit is
   raised, by 16 MiB and never by more than the file has room for, so that no
   machine waits for room inside the module, and those that do are woken. In that
   order: a disk too slow for the first try then costs the machines nothing to
   pay for. Machines that hold far more than they may are left to put it away
   first, with no brake on.
2. Everything the module holds is walked and checked against the layout its
   release is known to have. Were the layout another, this would not add up, and
   the relief is refused.
3. When the two releases lay a structure out differently, the new ones are
   written beside the old ones. Machines still run on the old ones.
4. The faults' gate closes. What is left is short: move the lists' heads and the
   put-away's state, exchange the two modules' pages of zeros, and set one
   pointer. The gate opens on the new module. A touch of memory that does not
   end in time opens the gate again, and between two tries the module's lock is
   let go of: that touch may be waiting for it.

Only one thing done with the machines' gate shut grows with their memory:
between 0.1.22 and the others, two bitmaps are copied, 64 MiB for each TiB the
machines map. On the real server the gate is shut 2 to 3 us without that copy, 28 us with it for
2.5 GiB of machines, and 126 to 130 for 10 GiB: some 13 ms for each TiB, at that rate.

Pages, layers and the slots of the put-away file are not copied, not even
visited: they change owner where they are. That is why a frozen layer shared by
ten clones is still shared after, and why the pages put away on disk stay on
disk.

### Converting between releases

From 0.1.22 to 0.1.24 the module's `Region` grew from 160 to 168 bytes, with two
new fields:

- `freezing`, 0 when no call is in the module, which the gate has just made
  sure of;
- `below`, one bit a page: *this region may map this page from a layer under
  its own*. The older release never kept it, so nothing can say which bits
  should be set. Zeros would be silently wrong: a machine would go on reading,
  for good, a page it has since written through another mapping. All ones is
  right, and costs one needless unmapping per page at most. (It is also what the
  module itself does when it freezes a region.)

The layouts are not written by hand. [`layouts/`](../layouts) reads the C of
each official package, works out each offset by C's rules, checks it against the sizes that
file asserts, and writes [`carry/layouts.h`](../carry/layouts.h).

What is not known is refused. The tool looks at both releases before it begins.
The relay looks again at what it finds in memory: a variable it has no rule for,
one whose size changed, an operation it does not stand for. For the old module
that is before anything is changed; for the new one, once it is loaded, and it
is then unloaded and the old one gets its name back.

### Three things done to the kernel's own objects

- A memory is a file of the module's own small file system, and its inode says
  which mount it is of. The old module takes its mount down as it goes, so
  `inode->i_sb` is set to the new module's, under the new module's lock.
- `module->name` is written, beside `kobject_rename()`: it is what `insmod` looks
  at for a module of the same name.
- On a kernel that shows modules' types, `/sys/kernel/btf/virtax_host` is the old
  module's, and the new one would be refused the name. It is removed first, and
  goes with the old module: until the next load, tools that read a module's BTF
  do not find virtax_host's.

### Locks, from the outside in

The relay's own (one step at a time), then the calls' gate, then the old
module's `virtax_mutex`, then the new one's, then the faults' gate. A fault
takes no lock before it enters its gate. `mmap_lock` is taken for reading while
hooks are moved, with none of the others but the first.

## What is refused, and what it looks like

| what | when | after |
|---|---|---|
| a task stopped inside the old module | adopt | the relay leaves, nothing changed |
| a call that does not end | hand over | retried for a minute; other calls wait outside meanwhile, 0.1 s at a time and then what the hand-over takes: see below |
| a full put-away file, and machines that hold all they may ([`tests/limit.py`](../tests/limit.py)) | hand over | the new module is unloaded; with room in the file it works |
| a release that is not known, a kernel that takes signed modules only | before it begins | nothing was done |
| a new module that is not as its release is known to be | hand over | the new module is unloaded |
| the new module does not accept the state | probation | handed back, unloaded |

While the calls' gate waits for a long call to end, and while a hand-over waits for what is on its
way to the put-away file, the worker's other calls wait too. In the measures with machines on the
real server that gate was shut 2.1 ms at the most. Under boxd's own suite, which gives up layers of
512 MiB while it is relieved twice a second or so, a call waited over 50 ms in 58 of 2,856 reliefs,
142 ms at the most and once 400. Machines do not pass by this gate to touch their memory.

A machine stuck in a fault, because the put-away file is full and it waits for room, makes the relief
refused rather than forced.

A relief begins with a wait of the kernel's own (`synchronize_rcu_tasks`), which a program busy with
nothing but long system calls can make last tens of seconds. Machines run on meanwhile.

The last one happens for real. 0.1.27 accepts a put-away limit of a single page,
with which no machine can go on (upstream #3071), and 0.1.28 rightly refuses it.
A host in that state cannot be handed to 0.1.28. The new module says so once it
already has the machines, and they go back before the worker's calls go on.
[`tests/real_refusal.sh`](../tests/real_refusal.sh) does exactly that.

## What it was tried on, and what to know

- **Kernels.** Linux 7.0 (Ubuntu's, x86-64 and arm64, and one built with KASAN), and
  6.17, 6.18, 7.1 and 7.4 (Ubuntu's builds of kernel.org's, x86-64). It needs `CONFIG_KALLSYMS_ALL`, and does not build without.
- **Machines.** x86-64 and arm64, up to eight processors on one socket, up to forty machines.
- **Lockdep** ties lock classes to addresses in the module that made the lock. Once that module is
  gone, lockdep says so once and turns itself off. Distribution kernels do not have it.
- **`/sys/module/virtax_host`** is missing for the few milliseconds between the old module giving
  up its name and the new one taking it. `/dev/virtax-*` never is.
- **The put-away limit** is raised by 16 MiB for the end of the hand-over, and up to 64 when a
  machine's fault is long to end. A machine that writes faster than the disk is then held up until
  that is put away: 85 ms at the most on a disk slowed to 60 MiB a second, and 43 without reliefs; with
  milliseconds added to every write, up to a second, and 0.4 without. With nothing on its way to the
  disk, 41 ms at the most.
- **On arm64** the proof reads the registers saved by an interrupt as well as the stack, for a leaf
  function interrupted there.

## Related work

Replacing a module's `vm_ops` and file operations under running machines is also what
[Vmem](https://arxiv.org/abs/2511.09961) does, for a module designed for it. On changing a kernel's
running state: [Swift et al.](https://pages.cs.wisc.edu/~swift/papers/live-update.pdf),
[Plugsched](https://github.com/aliyun/plugsched), livepatch, and the
[Live Update Orchestrator](https://docs.kernel.org/core-api/liveupdate.html).
