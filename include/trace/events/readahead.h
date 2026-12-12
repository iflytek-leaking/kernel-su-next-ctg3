#undef TRACE_SYSTEM
#define TRACE_SYSTEM readahead

#if !defined(_TRACE_READAHEAD_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TRACE_READAHEAD_H

#include <linux/tracepoint.h>

TRACE_EVENT(do_file_map,

	    TP_PROTO(unsigned long pageshift,
		     unsigned long pagesize, char *path, char *comm, bool in_pagecache),

	    TP_ARGS(pageshift, pagesize, path, comm, in_pagecache),

	    TP_STRUCT__entry(__field(unsigned long, pageshift)
				     __field(unsigned long, pagesize)
					 __string(file_path, path)
					 __string(comm_name, comm)
					 __field(bool, in_pagecache)),

	    TP_fast_assign(__entry->pageshift = pageshift;
			   __entry->pagesize = pagesize;
			   __assign_str(file_path, path);
			   __assign_str(comm_name, comm);
			   __entry->in_pagecache = in_pagecache;),

	    TP_printk("%s %lu %lu %d %s", __get_str(file_path), __entry->pageshift, __entry->pagesize, __entry->in_pagecache, __get_str(comm_name))
);
#endif
#include <trace/define_trace.h>
