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
   is looked at by an interrupt on its own CPU. There is no `stop_machine`.
3. Any word that *could* be a return address counts as one. The kernel's
   unwinder is asked only to dismiss a leftover, for a task that sleeps.

A task that came in *by* a gate leaves, on its own stack, a mark that is only
valid at that very address: it is what tells the two apart.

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
   up nobody else. The put-away limit is raised for that moment, by 64 MiB at
   the most and by no more than the file has room for, and the writes under way
   to the file are waited for: no page is between memory and disk.
2. Everything the module holds is walked and checked against the layout its
   release is known to have. Were the layout another, this would not add up, and
   the relief is refused.
3. When the two releases lay a structure out differently, the new ones are
   written beside the old ones. Machines still run on the old ones.
4. The faults' gate closes. What is left takes microseconds: copy the bitmaps
   that faults write, move the lists' heads and the put-away's state, exchange
   the two modules' pages of zeros, and set one pointer. The gate opens on the
   new module.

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

The layouts are not written by hand. [`layouts/`](../layouts) compiles the C of
each official package with one question added, `offsetof`, and writes
[`carry/layouts.h`](../carry/layouts.h).

What is not known is refused, before anything is touched: a release with no
layout here, a variable the relay has no rule for, a variable whose size
changed, an operation the relay does not stand for.

## What is refused, and what it looks like

| what | when | after |
|---|---|---|
| a task stopped inside the old module | adopt | the relay leaves, nothing changed |
| a call that does not end | hand over | retried for a minute, other calls never wait more than 0.1 s at a time |
| a full put-away file, and machines that hold all they may ([`tests/limit.py`](../tests/limit.py)) | hand over | the new module is unloaded; with room in the file it works |
| a new module of an unknown release | hand over | the new module is unloaded |
| the new module does not accept the state | probation | handed back, unloaded |

The last one happens for real. 0.1.27 accepts a put-away limit of a single page,
with which no machine can go on (upstream #3071), and 0.1.28 rightly refuses it.
A host in that state cannot be handed to 0.1.28. The new module says so once it
already has the machines, and they go back before the worker's calls go on. (The
tool used to ask after, and could then turn a put-away on again that the worker
had just turned off. The authors' own suite showed it.)
[`tests/real_refusal.sh`](../tests/real_refusal.sh) does exactly that.

## Where it could still be wrong

- **A leaf function interrupted on arm64.** The proof reads the registers saved
  by the interrupt as well as the stack. This is covered by the kill and soak
  tests, not by an argument for every compiler.
- **A kernel with lockdep** ties lock classes to addresses in the module that
  made the lock. Once that module is gone, lockdep says so once and turns itself
  off. Distribution kernels do not have it.
- **`/sys/module/virtax_host` is missing** for the few milliseconds between the
  old module giving up its name and the new one taking it. `/dev/virtax-*` never
  is.
- **The put-away limit is raised** by up to 64 MiB while the calls' gate is
  closed. A machine that writes that much in half a millisecond waits, and the
  relief is tried again. On a disk so slow that the writes under way take longer
  than a tenth of a second, calls wait for them: longer at each try, five
  seconds at the most.
