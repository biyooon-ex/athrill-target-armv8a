"""Instructions of the Cortex-A76 that need a feature check at execution."""

from glue_table import entry, register


for suffix, datasize, size in (("B", 8, 32), ("H", 16, 32), ("", 32, 32), ("", 64, 64)):
    entry("LDAPR%s_%dL_memop" % (suffix, size), "LDAPR%s <%st>, [<Xn|SP>{, #0}]" % (suffix, register(size)),
          "a64_pseudo_ldr_imm", "ls_imm",
          [("datasize", "%dU" % datasize), ("regsize", "%dU" % size), ("is_signed", "FALSE"), ("t", "{Rt}"),
           ("n", "{Rn}"), ("offset", "0U"), ("index", "A64Index_OFFSET"), ("access", "A64AccessType_ORDERED")],
          feature="LRCPC")
