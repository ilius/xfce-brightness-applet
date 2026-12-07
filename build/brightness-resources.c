#include <gio/gio.h>

#if defined (__ELF__) && ( __GNUC__ > 2 || (__GNUC__ == 2 && __GNUC_MINOR__ >= 6))
# define SECTION __attribute__ ((section (".gresource.brightness"), aligned (sizeof(void *) > 8 ? sizeof(void *) : 8)))
#else
# define SECTION
#endif

static const SECTION union { const guint8 data[1515]; const double alignment; void * const ptr;}  brightness_resource_data = {
  "\107\126\141\162\151\141\156\164\000\000\000\000\000\000\000\000"
  "\030\000\000\000\034\001\000\000\000\000\000\050\011\000\000\000"
  "\000\000\000\000\000\000\000\000\001\000\000\000\003\000\000\000"
  "\004\000\000\000\004\000\000\000\005\000\000\000\005\000\000\000"
  "\005\000\000\000\113\120\220\013\004\000\000\000\034\001\000\000"
  "\004\000\114\000\040\001\000\000\044\001\000\000\354\137\202\127"
  "\007\000\000\000\044\001\000\000\012\000\166\000\060\001\000\000"
  "\241\002\000\000\350\375\071\127\007\000\000\000\241\002\000\000"
  "\012\000\166\000\260\002\000\000\335\003\000\000\150\055\140\122"
  "\006\000\000\000\335\003\000\000\013\000\114\000\350\003\000\000"
  "\354\003\000\000\324\265\002\000\377\377\377\377\354\003\000\000"
  "\001\000\114\000\360\003\000\000\364\003\000\000\020\227\212\116"
  "\007\000\000\000\364\003\000\000\013\000\166\000\000\004\000\000"
  "\326\004\000\000\240\124\352\031\000\000\000\000\326\004\000\000"
  "\005\000\114\000\334\004\000\000\340\004\000\000\123\200\342\330"
  "\003\000\000\000\340\004\000\000\006\000\114\000\350\004\000\000"
  "\370\004\000\000\024\371\322\116\007\000\000\000\370\004\000\000"
  "\013\000\166\000\010\005\000\000\352\005\000\000\157\162\147\057"
  "\006\000\000\000\160\154\165\163\055\065\056\160\156\147\000\000"
  "\141\001\000\000\000\000\000\000\211\120\116\107\015\012\032\012"
  "\000\000\000\015\111\110\104\122\000\000\000\034\000\000\000\034"
  "\010\006\000\000\000\162\015\337\224\000\000\000\004\163\102\111"
  "\124\010\010\010\010\174\010\144\210\000\000\001\030\111\104\101"
  "\124\110\211\355\226\261\112\003\101\024\105\317\233\150\251\304"
  "\102\077\304\375\202\204\044\133\052\132\113\026\053\021\375\034"
  "\115\273\213\245\042\266\233\220\365\007\064\037\242\205\101\113"
  "\315\136\013\101\114\110\140\007\166\043\150\156\371\170\163\317"
  "\014\334\067\074\130\262\314\253\133\130\373\252\035\110\256\016"
  "\140\226\217\007\107\203\107\014\125\002\154\305\141\117\160\062"
  "\175\007\172\131\224\236\026\365\160\076\100\301\336\154\315\140"
  "\337\307\303\027\270\126\244\126\032\260\014\255\200\053\240\267"
  "\276\006\137\130\053\011\057\005\007\006\353\213\232\163\124\067"
  "\154\352\263\020\222\303\306\213\316\010\336\221\156\206\121\377"
  "\014\103\006\320\210\073\201\303\036\112\172\304\174\160\116\220"
  "\035\247\043\007\120\223\333\250\022\006\340\314\066\341\267\102"
  "\063\261\374\255\152\120\056\275\302\217\320\064\223\360\302\340"
  "\260\222\320\300\365\260\233\236\177\207\246\250\232\161\370\144"
  "\260\075\143\370\234\105\351\116\121\217\277\077\370\053\340\077"
  "\003\032\174\024\251\225\006\024\334\315\051\337\372\170\170\057"
  "\302\215\244\263\133\063\333\002\230\110\057\367\335\376\310\147"
  "\021\136\272\076\001\203\167\131\052\230\036\321\373\000\000\000"
  "\000\111\105\116\104\256\102\140\202\000\000\050\165\165\141\171"
  "\051\160\154\165\163\055\061\056\160\156\147\000\000\000\000\000"
  "\035\001\000\000\000\000\000\000\211\120\116\107\015\012\032\012"
  "\000\000\000\015\111\110\104\122\000\000\000\034\000\000\000\034"
  "\010\006\000\000\000\162\015\337\224\000\000\000\004\163\102\111"
  "\124\010\010\010\010\174\010\144\210\000\000\000\324\111\104\101"
  "\124\110\211\355\226\061\016\202\100\024\104\147\066\234\006\012"
  "\153\113\264\100\017\240\275\336\300\223\170\003\245\326\003\150"
  "\243\255\255\015\236\206\360\055\244\140\303\227\270\004\044\044"
  "\373\312\237\145\206\145\147\066\000\236\261\103\327\007\342\064"
  "\211\050\014\001\200\302\354\266\275\274\172\063\214\323\044\062"
  "\300\023\100\120\216\162\024\146\342\142\152\234\336\356\263\263"
  "\240\062\012\204\022\271\150\070\031\166\201\067\354\034\065\245"
  "\325\350\133\010\246\064\262\263\106\005\367\040\036\065\341\057"
  "\225\251\031\052\321\157\213\132\231\332\047\125\242\337\026\265"
  "\062\303\207\206\302\014\100\336\201\166\136\152\331\372\332\312"
  "\371\141\031\252\067\110\037\241\151\142\166\134\254\110\071\131"
  "\206\302\365\175\163\075\377\252\061\374\031\172\303\277\032\052"
  "\225\121\243\337\250\341\262\030\260\053\323\346\027\303\063\176"
  "\336\050\063\122\044\314\054\112\215\000\000\000\000\111\105\116"
  "\104\256\102\140\202\000\000\050\165\165\141\171\051\142\162\151"
  "\147\150\164\156\145\163\163\057\007\000\000\000\057\000\000\000"
  "\000\000\000\000\155\151\156\165\163\055\061\056\160\156\147\000"
  "\306\000\000\000\000\000\000\000\211\120\116\107\015\012\032\012"
  "\000\000\000\015\111\110\104\122\000\000\000\034\000\000\000\034"
  "\010\006\000\000\000\162\015\337\224\000\000\000\004\163\102\111"
  "\124\010\010\010\010\174\010\144\210\000\000\000\175\111\104\101"
  "\124\110\211\355\322\061\016\200\040\014\005\320\337\352\045\274"
  "\002\014\116\204\301\373\017\156\056\170\005\056\201\325\305\105"
  "\304\030\203\056\246\157\154\310\377\051\051\240\224\122\277\103"
  "\245\141\034\234\135\204\114\115\160\043\024\272\161\234\157\013"
  "\343\340\254\010\046\000\155\115\041\200\304\302\175\136\312\371"
  "\253\175\263\332\062\000\150\027\136\155\076\074\025\176\355\124"
  "\330\010\005\000\351\205\354\264\147\035\224\217\306\173\123\372"
  "\216\047\256\216\106\051\245\176\150\003\101\337\043\007\134\015"
  "\337\052\000\000\000\000\111\105\116\104\256\102\140\202\000\000"
  "\050\165\165\141\171\051\170\146\143\145\057\000\003\000\000\000"
  "\151\143\157\156\163\057\000\000\005\000\000\000\010\000\000\000"
  "\002\000\000\000\001\000\000\000\155\151\156\165\163\055\065\056"
  "\160\156\147\000\000\000\000\000\322\000\000\000\000\000\000\000"
  "\211\120\116\107\015\012\032\012\000\000\000\015\111\110\104\122"
  "\000\000\000\034\000\000\000\034\010\006\000\000\000\162\015\337"
  "\224\000\000\000\004\163\102\111\124\010\010\010\010\174\010\144"
  "\210\000\000\000\211\111\104\101\124\110\211\355\322\301\015\001"
  "\121\024\205\341\377\276\027\113\012\170\155\014\231\120\006\155"
  "\120\016\115\320\207\111\006\145\214\275\131\312\233\143\213\365"
  "\274\104\344\176\005\234\177\163\300\071\347\376\216\001\010\354"
  "\276\234\037\204\255\201\311\310\215\047\342\224\232\166\153\040"
  "\003\350\352\272\122\030\056\043\207\076\230\206\052\065\327\133"
  "\000\310\226\247\045\143\000\031\233\001\204\322\241\157\001\040"
  "\052\366\245\103\021\075\340\355\064\335\152\261\107\154\050\161"
  "\032\070\246\163\273\063\320\310\333\316\071\367\013\136\120\270"
  "\043\012\360\115\126\334\000\000\000\000\111\105\116\104\256\102"
  "\140\202\000\000\050\165\165\141\171\051" };

static GStaticResource static_resource = { brightness_resource_data.data, sizeof (brightness_resource_data.data) - 1 /* nul terminator */, NULL, NULL, NULL };

G_MODULE_EXPORT
GResource *brightness_get_resource (void);
GResource *brightness_get_resource (void)
{
  return g_static_resource_get_resource (&static_resource);
}
/* GLIB - Library of useful routines for C programming
 * Copyright (C) 1995-1997  Peter Mattis, Spencer Kimball and Josh MacDonald
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.	 See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

/*
 * Modified by the GLib Team and others 1997-2000.  See the AUTHORS
 * file for a list of people on the GLib Team.  See the ChangeLog
 * files for a list of changes.  These files are distributed with
 * GLib at ftp://ftp.gtk.org/pub/gtk/.
 */

#ifndef __G_CONSTRUCTOR_H__
#define __G_CONSTRUCTOR_H__

/*
  If G_HAS_CONSTRUCTORS is true then the compiler support *both* constructors and
  destructors, in a usable way, including e.g. on library unload. If not you're on
  your own.

  Some compilers need #pragma to handle this, which does not work with macros,
  so the way you need to use this is (for constructors):

  #ifdef G_DEFINE_CONSTRUCTOR_NEEDS_PRAGMA
  #pragma G_DEFINE_CONSTRUCTOR_PRAGMA_ARGS(my_constructor)
  #endif
  G_DEFINE_CONSTRUCTOR(my_constructor)
  static void my_constructor(void) {
   ...
  }

*/

#ifndef __GTK_DOC_IGNORE__

#if  __GNUC__ > 2 || (__GNUC__ == 2 && __GNUC_MINOR__ >= 7)

#define G_HAS_CONSTRUCTORS 1

#define G_DEFINE_CONSTRUCTOR(_func) static void __attribute__((constructor)) _func (void);
#define G_DEFINE_DESTRUCTOR(_func) static void __attribute__((destructor)) _func (void);

#elif defined (_MSC_VER)

/*
 * Only try to include gslist.h if not already included via glib.h,
 * so that items using gconstructor.h outside of GLib (such as
 * GResources) continue to build properly.
 */
#ifndef __G_LIB_H__
#include "gslist.h"
#endif

#include <stdlib.h>

#define G_HAS_CONSTRUCTORS 1

/* We do some weird things to avoid the constructors being optimized
 * away on VS2015 if WholeProgramOptimization is enabled. First we
 * make a reference to the array from the wrapper to make sure its
 * references. Then we use a pragma to make sure the wrapper function
 * symbol is always included at the link stage. Also, the symbols
 * need to be extern (but not dllexport), even though they are not
 * really used from another object file.
 */

/* We need to account for differences between the mangling of symbols
 * for x86 and x64/ARM/ARM64 programs, as symbols on x86 are prefixed
 * with an underscore but symbols on x64/ARM/ARM64 are not.
 */
#ifdef _M_IX86
#define G_MSVC_SYMBOL_PREFIX "_"
#else
#define G_MSVC_SYMBOL_PREFIX ""
#endif

#define G_DEFINE_CONSTRUCTOR(_func) G_MSVC_CTOR (_func, G_MSVC_SYMBOL_PREFIX)
#define G_DEFINE_DESTRUCTOR(_func) G_MSVC_DTOR (_func, G_MSVC_SYMBOL_PREFIX)

#define G_MSVC_CTOR(_func,_sym_prefix) \
  static void _func(void); \
  extern int (* _array ## _func)(void);              \
  int _func ## _wrapper(void);              \
  int _func ## _wrapper(void) { _func(); g_slist_find (NULL,  _array ## _func); return 0; } \
  __pragma(comment(linker,"/include:" _sym_prefix # _func "_wrapper")) \
  __pragma(section(".CRT$XCU",read)) \
  __declspec(allocate(".CRT$XCU")) int (* _array ## _func)(void) = _func ## _wrapper;

#define G_MSVC_DTOR(_func,_sym_prefix) \
  static void _func(void); \
  extern int (* _array ## _func)(void);              \
  int _func ## _constructor(void);              \
  int _func ## _constructor(void) { atexit (_func); g_slist_find (NULL,  _array ## _func); return 0; } \
   __pragma(comment(linker,"/include:" _sym_prefix # _func "_constructor")) \
  __pragma(section(".CRT$XCU",read)) \
  __declspec(allocate(".CRT$XCU")) int (* _array ## _func)(void) = _func ## _constructor;

#elif defined(__SUNPRO_C)

/* This is not tested, but i believe it should work, based on:
 * http://opensource.apple.com/source/OpenSSL098/OpenSSL098-35/src/fips/fips_premain.c
 */

#define G_HAS_CONSTRUCTORS 1

#define G_DEFINE_CONSTRUCTOR_NEEDS_PRAGMA 1
#define G_DEFINE_DESTRUCTOR_NEEDS_PRAGMA 1

#define G_DEFINE_CONSTRUCTOR_PRAGMA_ARGS(_func) \
  init(_func)
#define G_DEFINE_CONSTRUCTOR(_func) \
  static void _func(void);

#define G_DEFINE_DESTRUCTOR_PRAGMA_ARGS(_func) \
  fini(_func)
#define G_DEFINE_DESTRUCTOR(_func) \
  static void _func(void);

#else

/* constructors not supported for this compiler */

#endif

#endif /* __GTK_DOC_IGNORE__ */
#endif /* __G_CONSTRUCTOR_H__ */

#ifdef G_HAS_CONSTRUCTORS

#ifdef G_DEFINE_CONSTRUCTOR_NEEDS_PRAGMA
#pragma G_DEFINE_CONSTRUCTOR_PRAGMA_ARGS(brightnessresource_constructor)
#endif
G_DEFINE_CONSTRUCTOR(brightnessresource_constructor)
#ifdef G_DEFINE_DESTRUCTOR_NEEDS_PRAGMA
#pragma G_DEFINE_DESTRUCTOR_PRAGMA_ARGS(brightnessresource_destructor)
#endif
G_DEFINE_DESTRUCTOR(brightnessresource_destructor)

#else
#warning "Constructor not supported on this compiler, linking in resources will not work"
#endif

static void brightnessresource_constructor (void)
{
  g_static_resource_init (&static_resource);
}

static void brightnessresource_destructor (void)
{
  g_static_resource_fini (&static_resource);
}
