/* Transient recorder buffer, added to the CPU1 link. The address must equal
   SCOPE_RAM_ADDR in scope_shared.h. */
SECTIONS
{
   scope_ram : load = 0x013000, PAGE = 1, type = NOINIT
}
