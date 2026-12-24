/* Puts the code cache of the recompiler at the end of the text segment, the
   only memory the PS3 both writes and executes for applications. It takes no
   space in the file. Same method as Salsa64 (mk/rec-cache.ld).
   Use together with the SDK script: -T codecache.ld -T lv2.ld */
SECTIONS
{
	.dosbox_codecache (NOLOAD) : ALIGN(64K)
	{
		. = ALIGN(1M);
		KEEP (*(.dosbox_codecache))
	} : hdr_text
}
INSERT AFTER .sys_proc_prx_param;
