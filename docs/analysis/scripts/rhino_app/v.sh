#!/bin/bash
# usage: v.sh file start end [width]
sed -n "$2,$3p" "$1" | cut -c1-${4:-300} | grep -v '^\s*//IL\|CxxCallUnwindDtor\|try-fault\|^\s*[{}]\s*$\|^\s*throw;\|^\s*catch$\|^\s*try$\|SkipInit\|Interlocked\|CStringData\|IAtlStringMgr' | sed -e 's/_003C/</g;s/_003E/>/g;s/_0020/ /g;s/_002C/,/g;s/_003A/:/g;s/_002E/./g;s/_0040/@/g;s/_003F/?/g;s/_0024/$/g;s/ATL::CStringT<wchar_t,ATL::StrTraitATL<wchar_t,ATL::ChTraitsCRT<wchar_t> > >/CStringW/g;s/ATL::CStringT<char,ATL::StrTraitATL<char,ATL::ChTraitsCRT<char> > >/CStringA/g;s/^\t\t*/ /'
