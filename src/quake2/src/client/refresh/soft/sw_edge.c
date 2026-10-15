/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// sw_edge.c
#include <limits.h>
#include <stdint.h>
#include "header/local.h"

#ifdef YQ2_OPENFPGA
#include "openfpga/of_emit_q2.h"
#endif
/*
the complex cases add new polys on most lines, so dont optimize for keeping them the same
have multiple free span lists to try to get better coherence?
low depth complexity -- 1 to 3 or so

have a sentinal at both ends?
*/

// surfaces are generated in back to front order by the bsp, so if a surf
// pointer is greater than another one, it should be drawn in front
// surfaces[1] is the background, and is used as the active surface stack

edge_t	**newedges;
edge_t	**removeedges;
espan_t	*edge_basespans;
espan_t	*max_span_p;

static espan_t	*span_p;

int	r_currentkey;

static shift20_t	current_iv;
static shift20_t	edge_head_u_shift20, edge_tail_u_shift20;

static void (*pdrawfunc)(void);

static edge_t	edge_head;
static edge_t	edge_tail;
static edge_t	edge_aftertail;
static edge_t	edge_sentinel;
static float	fv;
static int	miplevel;

float	scale_for_mip;

static void R_GenerateSpans (void);
static void R_GenerateSpansBackward (void);

static void R_TrailingEdge (surf_t *surf, edge_t *edge);
static void R_InsertSpan (surf_t *surf, shift20_t iu);
static void R_CleanupSpan (void);

#ifdef YQ2_OPENFPGA
/*
==============================================================================
Array-based Active Edge Table — Structure-of-Arrays layout.

Ported from the hardware-proven Quake reference (r_edge.c): SoA splits
the hot fields into separate arrays for the single-issue in-order
pipeline; R_StepRemoveEdges_Array touches only aet_v_end[]/aet_u[]/
aet_u_step[] in one pass per scanline (replacing the linked-list
remove + step + re-sort walks), and sort_keys[] mirrors the sorted u
values so the nearly-sorted insertion sort compares flat ints instead
of double-indirected struct loads.

Pool arrays are sized to r_numallocatededges (every edge is inserted
at most once per frame). aet_emit_vend[] is filled at edge-emission
time in sw_rast.c (the scanline the edge dies on — same value the
stock path links into removeedges[]); both structures stay maintained
so sw_aet can A/B the paths at runtime.
==============================================================================
*/
static shift20_t *aet_u;
static shift20_t *aet_u_step;
static surfindex_t (*aet_surfs)[2];
static unsigned short *aet_v_end;
static int *aet_order;
static int *sort_keys;
static int aet_count;
static int aet_alloc;
static int aet_capacity;
static void (*pdrawfunc_array)(void);

unsigned short *aet_emit_vend;	/* filled by sw_rast.c at emission */

void
R_AllocAET(int count)
{
	free(aet_u); free(aet_u_step); free(aet_surfs);
	free(aet_v_end); free(aet_order); free(sort_keys);
	free(aet_emit_vend);

	aet_u = malloc(count * sizeof(*aet_u));
	aet_u_step = malloc(count * sizeof(*aet_u_step));
	aet_surfs = malloc(count * sizeof(*aet_surfs));
	aet_v_end = malloc(count * sizeof(*aet_v_end));
	aet_order = malloc(count * sizeof(*aet_order));
	sort_keys = malloc(count * sizeof(*sort_keys));
	aet_emit_vend = malloc(count * sizeof(*aet_emit_vend));

	if (!aet_u || !aet_u_step || !aet_surfs || !aet_v_end ||
		!aet_order || !sort_keys || !aet_emit_vend)
	{
		Com_Printf("R_AllocAET: out of memory, array AET disabled\n");
		free(aet_u); aet_u = NULL;
		free(aet_u_step); aet_u_step = NULL;
		free(aet_surfs); aet_surfs = NULL;
		free(aet_v_end); aet_v_end = NULL;
		free(aet_order); aet_order = NULL;
		free(sort_keys); sort_keys = NULL;
		free(aet_emit_vend); aet_emit_vend = NULL;
		aet_capacity = 0;
		return;
	}

	aet_capacity = count;
}

/*
==============
R_InsertNewEdges_Array

Merge the sorted newedges[v] linked list into the sorted aet arrays.
The reversal + right-to-left merge preserves the newedges order for
equal u (the trailer-after-leader tiebreak encoded in list order).
==============
*/
static void
R_InsertNewEdges_Array (edge_t *edgestoadd)
{
	edge_t *rev, *next;
	int new_count, first_new, i, k, n;

	/* reverse to descending u for the right-to-left merge */
	rev = NULL;
	new_count = 0;
	while (edgestoadd)
	{
		next = edgestoadd->next;
		edgestoadd->next = rev;
		rev = edgestoadd;
		new_count++;
		edgestoadd = next;
	}

	if (aet_alloc + new_count > aet_capacity)
	{
		/* cannot happen while pool == r_numallocatededges; guard anyway */
		return;
	}

	first_new = aet_alloc;
	while (rev)
	{
		int idx = aet_alloc++;

		aet_u[idx] = rev->u;
		aet_u_step[idx] = rev->u_step;
		aet_surfs[idx][0] = rev->surfs[0];
		aet_surfs[idx][1] = rev->surfs[1];
		aet_v_end[idx] = aet_emit_vend[rev - r_edges];
		rev = rev->next;
	}

	i = aet_count - 1;
	k = aet_count + new_count - 1;
	n = 0;

	while (n < new_count)
	{
		/* >= : on an exact-u tie the EXISTING edge takes the higher
		 * slot, so new edges land BEFORE equal-u existing ones —
		 * matching stock R_InsertNewEdges (the reference used strict >
		 * here, a span-affecting tie-break divergence for coplanar
		 * equal-key surfaces). */
		if (i >= 0 && sort_keys[i] >= aet_u[first_new + n])
		{
			sort_keys[k] = sort_keys[i];
			aet_order[k--] = aet_order[i--];
		}
		else
		{
			sort_keys[k] = aet_u[first_new + n];
			aet_order[k--] = first_new + n;
			n++;
		}
	}

	aet_count += new_count;
}

/*
==============
R_StepRemoveEdges_Array

One pass per scanline: drop edges whose v_end == iv, step u for the
survivors, rewrite order/keys compacted, then restore order with a
nearly-sorted insertion sort.
==============
*/
static void
R_StepRemoveEdges_Array (int iv)
{
	int i, j, n, sorted;

	n = aet_count;
	sorted = 1;
	for (i = 0, j = 0; i < n; i++)
	{
		int idx = aet_order[i];
		int u;

		if (aet_v_end[idx] == iv)
			continue;

		u = aet_u[idx] + aet_u_step[idx];
		aet_u[idx] = u;
		aet_order[j] = idx;
		sort_keys[j] = u;
		/* Stepping u only reorders where a survivor's stepped key drops
		 * below its predecessor's; on most scanlines (near-vertical edges,
		 * equal/zero u_step) the compacted sequence stays sorted, so the
		 * insertion-sort below is a no-op. Flag any inversion and skip the
		 * whole sort when there is none — byte-identical result, saves the
		 * j-element scan + shuffle per stable line. */
		if (j > 0 && u < sort_keys[j - 1])
			sorted = 0;
		j++;
	}
	aet_count = j;

	if (sorted)
		return;

	for (i = 1; i < j; i++)
	{
		int key = sort_keys[i];

		if (key < sort_keys[i - 1])
		{
			int idx = aet_order[i];
			int k = i - 1;

			do
			{
				sort_keys[k + 1] = sort_keys[k];
				aet_order[k + 1] = aet_order[k];
				k--;
			} while (k >= 0 && sort_keys[k] > key);
			sort_keys[k + 1] = key;
			aet_order[k + 1] = idx;
		}
	}
}

/*
==============
R_TrailingEdge_A
==============
*/
static void
R_TrailingEdge_A (surf_t *surf, int u)
{
	if (--surf->spanstate == 0)
	{
		if (surf == surfaces[1].next)
		{
			shift20_t iu = u >> shift_size;

			if (iu < edge_head_u_shift20)
				iu = edge_head_u_shift20;
			else if (iu > edge_tail_u_shift20)
				iu = edge_tail_u_shift20;

			R_InsertSpan (surf, iu);
			surf->next->last_u = iu;
		}

		surf->prev->next = surf->next;
		surf->next->prev = surf->prev;
	}
}

/*
==============
R_LeadingEdge_A
==============
*/
static void
R_LeadingEdge_A (int surf_idx, int u)
{
	surf_t *surf, *surf2;
	shift20_t iu;
	float fu, newzi, testzi, newzitop, newzibottom;
	float surf_zi_base = 0.0f;

	if (!surf_idx)
		return;

	surf = &surfaces[surf_idx];

	if (++surf->spanstate == 1)
	{
		surf2 = surfaces[1].next;

		if (surf->key < surf2->key)
			goto newtop;

		if (surf->insubmodel)
		{
			fu = (float)(u - (1 << shift_size) + 1) *
				(1.0f / (float)(1 << shift_size));
			surf_zi_base = surf->d_ziorigin + fv * surf->d_zistepv;
		}
		else
		{
			fu = 0.0f;
		}

		if (surf->insubmodel && (surf->key == surf2->key))
		{
			newzi = surf_zi_base + fu * surf->d_zistepu;
			newzibottom = newzi * 0.99f;

			testzi = surf2->d_ziorigin + fv * surf2->d_zistepv +
				fu * surf2->d_zistepu;

			if (newzibottom >= testzi)
				goto newtop;

			newzitop = newzi * 1.01f;
			if (newzitop >= testzi)
			{
				if (surf->d_zistepu >= surf2->d_zistepu)
					goto newtop;
			}
		}

continue_search:
		do
		{
			surf2 = surf2->next;
		} while (surf->key > surf2->key);

		if (surf->key == surf2->key)
		{
			if (!surf->insubmodel)
				goto continue_search;

			newzi = surf_zi_base + fu * surf->d_zistepu;
			newzibottom = newzi * 0.99f;

			testzi = surf2->d_ziorigin + fv * surf2->d_zistepv +
				fu * surf2->d_zistepu;

			if (newzibottom >= testzi)
				goto gotposition;

			newzitop = newzi * 1.01f;
			if (newzitop >= testzi)
			{
				if (surf->d_zistepu >= surf2->d_zistepu)
					goto gotposition;
			}

			goto continue_search;
		}

		goto gotposition;

newtop:
		iu = u >> shift_size;
		if (iu < edge_head_u_shift20)
			iu = edge_head_u_shift20;
		else if (iu > edge_tail_u_shift20)
			iu = edge_tail_u_shift20;

		R_InsertSpan (surf2, iu);
		surf->last_u = iu;

gotposition:
		surf->next = surf2;
		surf->prev = surf2->prev;
		surf2->prev->next = surf;
		surf2->prev = surf;
	}
}

/*
==============
R_LeadingEdgeBackwards_A
==============
*/
static void
R_LeadingEdgeBackwards_A (int surf_idx, int u)
{
	surf_t *surf, *surf2;
	shift20_t iu;

	surf = &surfaces[surf_idx];

	if (++surf->spanstate == 1)
	{
		surf2 = surfaces[1].next;

		if (surf->key > surf2->key)
			goto newtop;

		if (surf->insubmodel && (surf->key == surf2->key))
			goto newtop;

continue_search:
		do
		{
			surf2 = surf2->next;
		} while (surf->key < surf2->key);

		if (surf->key == surf2->key)
		{
			if (!surf->insubmodel)
				goto continue_search;
		}

		goto gotposition;

newtop:
		iu = u >> shift_size;
		if (iu < edge_head_u_shift20)
			iu = edge_head_u_shift20;
		else if (iu > edge_tail_u_shift20)
			iu = edge_tail_u_shift20;

		R_InsertSpan (surf2, iu);
		surf->last_u = iu;

gotposition:
		surf->next = surf2;
		surf->prev = surf2->prev;
		surf2->prev->next = surf;
		surf2->prev = surf;
	}
}

/*
==============
R_GenerateSpans_Array
==============
*/
static void
R_GenerateSpans_Array (void)
{
	int i;

	surfaces[1].next = surfaces[1].prev = &surfaces[1];
	surfaces[1].last_u = edge_head_u_shift20;

	for (i = 0; i < aet_count; i++)
	{
		int idx = aet_order[i];
		int u = sort_keys[i];
		surfindex_t s0 = aet_surfs[idx][0];
		surfindex_t s1 = aet_surfs[idx][1];

		if (s0)
		{
			R_TrailingEdge_A (&surfaces[s0], u);
			if (!s1)
				continue;
		}

		R_LeadingEdge_A (s1, u);
	}

	R_CleanupSpan ();
}

/*
==============
R_GenerateSpansBackward_Array
==============
*/
static void
R_GenerateSpansBackward_Array (void)
{
	int i;

	surfaces[1].next = surfaces[1].prev = &surfaces[1];
	surfaces[1].last_u = edge_head_u_shift20;

	for (i = 0; i < aet_count; i++)
	{
		int idx = aet_order[i];
		int u = sort_keys[i];
		surfindex_t s0 = aet_surfs[idx][0];
		surfindex_t s1 = aet_surfs[idx][1];

		if (s0)
			R_TrailingEdge_A (&surfaces[s0], u);

		if (s1)
			R_LeadingEdgeBackwards_A (s1, u);
	}

	R_CleanupSpan ();
}
#endif /* YQ2_OPENFPGA */

/*
===============================================================================

EDGE SCANNING

===============================================================================
*/

/*
==============
R_BeginEdgeFrame
==============
*/
void
R_BeginEdgeFrame (void)
{
	surfaces[1].spans = NULL;	// no background spans yet
	surfaces[1].flags = SURF_DRAWBACKGROUND;

	// put the background behind everything in the world
	if (sw_draworder->value)
	{
		pdrawfunc = R_GenerateSpansBackward;
#ifdef YQ2_OPENFPGA
		pdrawfunc_array = R_GenerateSpansBackward_Array;
#endif
		surfaces[1].key = 0;
		r_currentkey = 1;
	}
	else
	{
		pdrawfunc = R_GenerateSpans;
#ifdef YQ2_OPENFPGA
		pdrawfunc_array = R_GenerateSpans_Array;
#endif
		surfaces[1].key = 0x7FFfFFFF;
		r_currentkey = 0;
	}

	if ((r_refdef.vrectbottom - r_refdef.vrect.y) > 0)
	{
		memset(newedges + r_refdef.vrect.y, 0,
			(r_refdef.vrectbottom - r_refdef.vrect.y) * sizeof(edge_t*));
		memset(removeedges + r_refdef.vrect.y, 0,
			(r_refdef.vrectbottom - r_refdef.vrect.y) * sizeof(edge_t*));
	}
}

/*
==============
R_InsertNewEdges

Adds the edges in the linked list edgestoadd, adding them to the edges in the
linked list edgelist.  edgestoadd is assumed to be sorted on u, and non-empty
(this is actually newedges[v]).  edgelist is assumed to be sorted on u, with a
sentinel at the end (actually, this is the active edge table starting at
edge_head.next).
==============
*/
static void
R_InsertNewEdges (edge_t *edgestoadd, edge_t *edgelist)
{
	edge_t	*next_edge;

	do
	{
		next_edge = edgestoadd->next;

		while (edgelist->u < edgestoadd->u)
		{
			edgelist = edgelist->next;
		}

		// insert edgestoadd before edgelist
		edgestoadd->next = edgelist;
		edgestoadd->prev = edgelist->prev;
		edgelist->prev->next = edgestoadd;
		edgelist->prev = edgestoadd;
	} while ((edgestoadd = next_edge) != NULL);
}

/*
==============
R_RemoveEdges
==============
*/
static void
R_RemoveEdges (edge_t *pedge)
{

	do
	{
		pedge->next->prev = pedge->prev;
		pedge->prev->next = pedge->next;
	} while ((pedge = pedge->nextremove) != NULL);
}

/*
==============
R_StepActiveU
==============
*/
static void
R_StepActiveU (edge_t *pedge)
{
	edge_t	*pnext_edge, *pwedge;

	while (1)
	{
		pedge->u += pedge->u_step;
		if (pedge->u < pedge->prev->u)
		{
			if (pedge == &edge_aftertail)
				return;

			if (pedge->prev == &edge_head)
			{
				Com_Printf("Already in head.\n");
			}

			// push it back to keep it sorted
			pnext_edge = pedge->next;

			// pull the edge out of the edge list
			pedge->next->prev = pedge->prev;
			pedge->prev->next = pedge->next;

			// find out where the edge goes in the edge list
			pwedge = pedge->prev->prev;

			while (pwedge->u > pedge->u)
			{
				pwedge = pwedge->prev;
			}

			// put the edge back into the edge list
			pedge->next = pwedge->next;
			pedge->prev = pwedge;
			pedge->next->prev = pedge;
			pwedge->next = pedge;

			pedge = pnext_edge;
			if (pedge == &edge_tail)
				return;
		}
		else
		{
			pedge = pedge->next;
		}
	}
}

static void
R_InsertSpan (surf_t *surf, shift20_t iu)
{
	if (iu > surf->last_u)
	{
		espan_t *span;

#ifdef YQ2_OPENFPGA
		/* Defensive hard bound. R_ScanEdges reserves vrect.width spans
		 * before each scanline, which normally suffices (visible spans
		 * tile the row). But this is the ONLY span_p++ site, and if that
		 * invariant is ever violated, an unchecked increment walks off
		 * edge_basespans -- a malloc'd HEAP buffer -- writing espan_t
		 * (including the pnext heap pointer) over an adjacent heap block's
		 * zhead. That is the deterministic cvar-list-head corruption
		 * (Z_MAGIC clobbered -> "CVAR LIST CORRUPT"). Never write past the
		 * buffer: drop the span and request a bigger buffer next frame. */
		if (span_p >= max_span_p)
		{
			r_outedgebasespans = true;
			return;
		}
#endif
		span = span_p++;
		span->u = surf->last_u;
		span->count = iu - span->u;
		span->v = current_iv;
		span->pnext = surf->spans;
		surf->spans = span;
	}
}

/*
==============
R_CleanupSpan
==============
*/
static void
R_CleanupSpan (void)
{
	surf_t		*surf;

	// now that we've reached the right edge of the screen, we're done with any
	// unfinished surfaces, so emit a span for whatever's on top
	surf = surfaces[1].next;
	R_InsertSpan (surf, edge_tail_u_shift20);

	// reset spanstate for all surfaces in the surface stack
	do
	{
		surf->spanstate = 0;
		surf = surf->next;
	} while (surf != &surfaces[1]);
}


/*
==============
D_SurfSearchBackwards
==============
*/
static surf_t*
D_SurfSearchBackwards(const surf_t *surf, surf_t *surf2)
{
	do
	{
		do
		{
			surf2 = surf2->next;
		} while (surf->key < surf2->key);

		// if it's two surfaces on the same plane, the one that's already
		// active is in front, so keep going unless it's a bmodel
		// must be two bmodels in the same leaf; don't care which is really
		// in front, because they'll never be farthest anyway
	} while (surf->key == surf2->key && !surf->insubmodel);

	return surf2;
}


/*
==============
R_LeadingEdgeBackwards
==============
*/
static void
R_LeadingEdgeBackwards (const edge_t *edge)
{
	surf_t		*surf, *surf2;

	// it's adding a new surface in, so find the correct place
	surf = &surfaces[edge->surfs[1]];

	// don't start a span if this is an inverted span, with the end
	// edge preceding the start edge (that is, we've already seen the
	// end edge)
	if (++surf->spanstate == 1)
	{
		surf2 = surfaces[1].next;

		// if it's two surfaces on the same plane, the one that's already
		// active is in front, so keep going unless it's a bmodel
		// must be two bmodels in the same leaf; don't care, because they'll
		// never be farthest anyway
		if (surf->key > surf2->key || (surf->insubmodel && (surf->key == surf2->key))) {
			shift20_t	iu;

			// emit a span (obscures current top)
			iu = edge->u >> shift_size;

			R_InsertSpan (surf2, iu);

			// set last_u on the new span
			surf->last_u = iu;
		}
		else
		{
			surf2 = D_SurfSearchBackwards(surf, surf2);
		}

		// insert before surf2
		surf->next = surf2;
		surf->prev = surf2->prev;
		surf2->prev->next = surf;
		surf2->prev = surf;
	}
}


/*
==============
R_TrailingEdge
==============
*/
static void
R_TrailingEdge (surf_t *surf, edge_t *edge)
{
	// don't generate a span if this is an inverted span, with the end
	// edge preceding the start edge (that is, we haven't seen the
	// start edge yet)
	if (--surf->spanstate == 0)
	{
		if (surf == surfaces[1].next)
		{
			shift20_t iu;

			// emit a span (current top going away)
			iu = edge->u >> shift_size;
			R_InsertSpan (surf, iu);

			// set last_u on the surface below
			surf->next->last_u = iu;
		}

		surf->prev->next = surf->next;
		surf->next->prev = surf->prev;
	}
}

/*
==============
D_SurfSearchForward
==============
*/
static surf_t*
D_SurfSearchForward(const surf_t *surf, surf_t *surf2)
{
	do
	{
		do
		{
			surf2 = surf2->next;
		} while (surf->key > surf2->key);
		// if it's two surfaces on the same plane, the one that's already
		// active is in front, so keep going unless it's a bmodel
	} while (surf->key == surf2->key && !surf->insubmodel);

	return surf2;
}

/*
==============
R_LeadingEdgeSearch
==============
*/
static surf_t*
R_LeadingEdgeSearch (const edge_t *edge, const surf_t *surf, surf_t *surf2)
{
	float	testzi, newzitop;

	do
	{
		float	fu, newzi, newzibottom;

		surf2 = D_SurfSearchForward(surf, surf2);

		if (surf->key != surf2->key)
			return surf2;

		// must be two bmodels in the same leaf; sort on 1/z
		fu = (float)(edge->u - (1<<shift_size) + 1) * (1.0 / (1<<shift_size));
		newzi = surf->d_ziorigin + fv*surf->d_zistepv +
				fu*surf->d_zistepu;
		newzibottom = newzi * 0.99;

		testzi = surf2->d_ziorigin + fv*surf2->d_zistepv +
				fu*surf2->d_zistepu;

		if (newzibottom >= testzi)
		{
			return surf2;
		}

		newzitop = newzi * 1.01;
	}
	while(newzitop < testzi || surf->d_zistepu < surf2->d_zistepu);

	return surf2;
}

/*
==============
R_InsertBeforeSurf
==============
*/
static void
R_InsertBeforeSurf(surf_t *surf, surf_t *surf2)
{
	surf->next = surf2;
	surf->prev = surf2->prev;
	surf2->prev->next = surf;
	surf2->prev = surf;
}

/*
==============
R_EmitSpanBeforeTop
==============
*/
static void
R_EmitSpanBeforeTop(const edge_t *edge, surf_t *surf, surf_t *surf2)
{
	shift20_t	iu;

	iu = edge->u >> shift_size;

	R_InsertSpan (surf2, iu);

	// set last_u on the new span
	surf->last_u = iu;

	// insert before surf2
	R_InsertBeforeSurf(surf, surf2);
}

/*
==============
R_LeadingEdge
==============
*/
static void
R_LeadingEdge (const edge_t *edge)
{
	if (edge->surfs[1])
	{
		surf_t		*surf;

		// it's adding a new surface in, so find the correct place
		surf = &surfaces[edge->surfs[1]];

		// don't start a span if this is an inverted span, with the end
		// edge preceding the start edge (that is, we've already seen the
		// end edge)
		if (++surf->spanstate == 1)
		{
			surf_t		*surf2;

			surf2 = surfaces[1].next;

			if (surf->key < surf2->key)
			{
				// emit a span (obscures current top)
				R_EmitSpanBeforeTop(edge, surf, surf2);
				return;
			}

			// if it's two surfaces on the same plane, the one that's already
			// active is in front, so keep going unless it's a bmodel
			if (surf->insubmodel && (surf->key == surf2->key))
			{
				float	fu, newzi, testzi, newzitop, newzibottom;

				// must be two bmodels in the same leaf; sort on 1/z
				fu = (float)(edge->u - (1<<shift_size) + 1) * (1.0 / (1<<shift_size));
				newzi = surf->d_ziorigin + fv*surf->d_zistepv +
						fu*surf->d_zistepu;
				newzibottom = newzi * 0.99;

				testzi = surf2->d_ziorigin + fv*surf2->d_zistepv +
						fu*surf2->d_zistepu;

				if (newzibottom >= testzi)
				{
					// emit a span (obscures current top)
					R_EmitSpanBeforeTop(edge, surf, surf2);
					return;
				}

				newzitop = newzi * 1.01;
				if (newzitop >= testzi)
				{
					if (surf->d_zistepu >= surf2->d_zistepu)
					{
						// emit a span (obscures current top)
						R_EmitSpanBeforeTop(edge, surf, surf2);
						return;
					}
				}
			}

			surf2 = R_LeadingEdgeSearch (edge, surf, surf2);
			// insert before surf2
			R_InsertBeforeSurf(surf, surf2);
		}
	}
}

/*
==============
R_GenerateSpans
==============
*/
static void
R_GenerateSpans (void)
{
	edge_t			*edge;
	surf_t			*surf;

	// clear active surfaces to just the background surface
	surfaces[1].next = surfaces[1].prev = &surfaces[1];
	surfaces[1].last_u = edge_head_u_shift20;

	// generate spans
	for (edge=edge_head.next ; edge != &edge_tail; edge=edge->next)
	{
		if (edge->surfs[0])
		{
			// it has a left surface, so a surface is going away for this span
			surf = &surfaces[edge->surfs[0]];

			R_TrailingEdge (surf, edge);

			if (!edge->surfs[1])
				continue;
		}

		R_LeadingEdge (edge);
	}

	R_CleanupSpan ();
}

/*
==============
R_GenerateSpansBackward
==============
*/
static void
R_GenerateSpansBackward (void)
{
	edge_t			*edge;

	// clear active surfaces to just the background surface
	surfaces[1].next = surfaces[1].prev = &surfaces[1];
	surfaces[1].last_u = edge_head_u_shift20;

	// generate spans
	for (edge=edge_head.next ; edge != &edge_tail; edge=edge->next)
	{
		if (edge->surfs[0])
			R_TrailingEdge (&surfaces[edge->surfs[0]], edge);

		if (edge->surfs[1])
			R_LeadingEdgeBackwards (edge);
	}

	R_CleanupSpan ();
}

static void D_DrawSurfaces (entity_t *currententity, const surf_t *surface);

/*
==============
R_ScanEdges

Input:
newedges[] array
	this has links to edges, which have links to surfaces

Output:
Each surface has a linked list of its visible spans

==============
*/
void
R_ScanEdges (entity_t *currententity, const surf_t *surface)
{
	shift20_t	iv, bottom;
	surf_t		*s;

	// clear the surface span pointers
	for (s = &surfaces[1] ; s<surf_max ; s++)
	{
		s->last_u = 0;
		s->spans = NULL;
	}

	span_p = edge_basespans;
	if (span_p + r_refdef.vrect.width >= max_span_p)
	{
		// Need to more space
		r_outedgebasespans = true;

		return;
	}

	// clear active edges to just the background edges around the whole screen
	// FIXME: most of this only needs to be set up once
	edge_head.u = r_refdef.vrect.x << shift_size;
	edge_head_u_shift20 = edge_head.u >> shift_size;
	edge_head.u_step = 0;
	edge_head.prev = NULL;
	edge_head.next = &edge_tail;
	edge_head.surfs[0] = 0;
	edge_head.surfs[1] = 1;

	edge_tail.u = (r_refdef.vrectright << shift_size) + (1 << shift_size) - 1;
	edge_tail_u_shift20 = edge_tail.u >> shift_size;
	edge_tail.u_step = 0;
	edge_tail.prev = &edge_head;
	edge_tail.next = &edge_aftertail;
	edge_tail.surfs[0] = 1;
	edge_tail.surfs[1] = 0;

	edge_aftertail.u = -1;	// force a move
	edge_aftertail.u_step = 0;
	edge_aftertail.next = &edge_sentinel;
	edge_aftertail.prev = &edge_tail;

	// FIXME: do we need this now that we clamp x in r_draw.c?
	edge_sentinel.u = INT_MAX; // make sure nothing sorts past this
	edge_sentinel.prev = &edge_aftertail;

	//
	// process all scan lines
	//
	bottom = r_refdef.vrectbottom - 1;

#ifdef YQ2_OPENFPGA
	if (sw_aet && sw_aet->value && aet_capacity >= r_numallocatededges)
	{
		// Structure-of-arrays AET (ported from the proven reference):
		// one compact pass per scanline replaces the linked-list
		// remove + step + re-sort walks.
		aet_count = 0;
		aet_alloc = 0;

		for (iv = r_refdef.vrect.y; iv < bottom; iv++)
		{
			current_iv = iv;
			fv = (float)iv;

			surfaces[1].spanstate = 1;

			if (newedges[iv])
				R_InsertNewEdges_Array (newedges[iv]);

			(*pdrawfunc_array) ();

			if (span_p + r_refdef.vrect.width >= max_span_p)
			{
				D_DrawSurfaces (currententity, surface);

				for (s = &surfaces[1]; s < surface; s++)
					s->spans = NULL;

				span_p = edge_basespans;
				r_outedgebasespans = true;
			}

			R_StepRemoveEdges_Array (iv);
		}

		current_iv = iv;
		fv = (float)iv;
		surfaces[1].spanstate = 1;

		if (newedges[iv])
			R_InsertNewEdges_Array (newedges[iv]);

		(*pdrawfunc_array) ();

		D_DrawSurfaces (currententity, surface);
		return;
	}
#endif

	for (iv=r_refdef.vrect.y ; iv<bottom ; iv++)
	{
		current_iv = iv;
		fv = (float)iv;

		// mark that the head (background start) span is pre-included
		surfaces[1].spanstate = 1;

		if (newedges[iv])
		{
			// Update AET with GET event
			R_InsertNewEdges (newedges[iv], edge_head.next);
		}

		// Generate spans
		(*pdrawfunc) ();

		// flush the span list if we can't be sure we have enough spans left for
		// the next scan
		if (span_p + r_refdef.vrect.width >= max_span_p)
		{
			// Draw stuff on screen
			D_DrawSurfaces (currententity, surface);

			// clear the surface span pointers
			for (s = &surfaces[1] ; s<surface ; s++)
				s->spans = NULL;

			span_p = edge_basespans;

			// Need to more space
			r_outedgebasespans = true;
		}

		if (removeedges[iv])
			R_RemoveEdges (removeedges[iv]);

		if (edge_head.next != &edge_tail)
			R_StepActiveU (edge_head.next);
	}

	// do the last scan (no need to step or sort or remove on the last scan)
	current_iv = iv;
	fv = (float)iv;

	// mark that the head (background start) span is pre-included
	surfaces[1].spanstate = 1;

	// Flush span buffer
	if (newedges[iv])
		// Update AET with GET event
		R_InsertNewEdges (newedges[iv], edge_head.next);

	// Update AET with GET event
	(*pdrawfunc) ();

	// draw whatever's left in the span list
	D_DrawSurfaces (currententity, surface);
}


/*
=========================================================================

SURFACE FILLING

=========================================================================
*/

static msurface_t		*pface;
static surfcache_t		*pcurrentcache;
static vec3_t			transformed_modelorg;
static vec3_t			world_transformed_modelorg;

/*
=============
D_MipLevelForScale
=============
*/
static int
D_MipLevelForScale (float scale)
{
	int	lmiplevel = NUM_MIPS-1, i;

	for (i=0; i < NUM_MIPS-1; i ++)
	{
		if (scale >= d_scalemip[i])
		{
			lmiplevel = i;
			break;
		}
	}

	if (lmiplevel < d_minmip)
		lmiplevel = d_minmip;

	return lmiplevel;
}


/*
==============
D_FlatFillSurface

Simple single color fill with no texture mapping
==============
*/
static void
D_FlatFillSurface (surf_t *surf, pixel_t color)
{
	espan_t	*span;

	for (span=surf->spans ; span ; span=span->pnext)
	{
		pixel_t   *pdest;

		pdest = d_viewbuffer + vid_buffer_width*span->v + span->u;
		memset(pdest,  color&0xFF, span->count * sizeof(pixel_t));
	}
}


/*
==============
D_CalcGradients
==============
*/
static void
D_CalcGradients (msurface_t *pface, float d_ziorigin, float d_zistepu, float d_zistepv)
{
	float		mipscale;
	vec3_t		p_temp1;
	vec3_t		p_saxis, p_taxis;
	float		t;

	mipscale = 1.0 / (float)(1 << miplevel);

	TransformVector (pface->texinfo->vecs[0], p_saxis);
	TransformVector (pface->texinfo->vecs[1], p_taxis);

	t = xscaleinv * mipscale;
	d_sdivzstepu = p_saxis[0] * t;
	d_tdivzstepu = p_taxis[0] * t;

	t = yscaleinv * mipscale;
	d_sdivzstepv = -p_saxis[1] * t;
	d_tdivzstepv = -p_taxis[1] * t;

	d_sdivzorigin = p_saxis[2] * mipscale - xcenter * d_sdivzstepu -
			ycenter * d_sdivzstepv;
	d_tdivzorigin = p_taxis[2] * mipscale - xcenter * d_tdivzstepu -
			ycenter * d_tdivzstepv;

	VectorScale (transformed_modelorg, mipscale, p_temp1);

	t = SHIFT16XYZ_MULT * mipscale;
	sadjust = ((int)(DotProduct (p_temp1, p_saxis) * SHIFT16XYZ_MULT + 0.5)) -
			((pface->texturemins[0] << SHIFT16XYZ) >> miplevel)
			+ pface->texinfo->vecs[0][3]*t;
	tadjust = ((int)(DotProduct (p_temp1, p_taxis) * SHIFT16XYZ_MULT + 0.5)) -
			((pface->texturemins[1] << SHIFT16XYZ) >> miplevel)
			+ pface->texinfo->vecs[1][3]*t;

	// changing flow speed for non-warping textures.
	if (pface->texinfo->flags & SURF_FLOWING)
	{
		if(pface->texinfo->flags & SURF_WARP)
			sadjust += SHIFT16XYZ_MULT * (-128 * ( (r_newrefdef.time * 0.25) - (int)(r_newrefdef.time * 0.25) ));
		else
			sadjust += SHIFT16XYZ_MULT * (-128 * ( (r_newrefdef.time * 0.77) - (int)(r_newrefdef.time * 0.77) ));
	}

	//
	// -1 (-epsilon) so we never wander off the edge of the texture
	//
	bbextents = ((pface->extents[0] << SHIFT16XYZ) >> miplevel) - 1;
	bbextentt = ((pface->extents[1] << SHIFT16XYZ) >> miplevel) - 1;
}


/*
==============
D_BackgroundSurf

The grey background filler seen when there is a hole in the map
==============
*/
static void
D_BackgroundSurf (surf_t *s)
{
	D_FlatFillSurface (s, (int)sw_clearcolor->value & 0xFF);
	// set up a gradient for the background surface that places it
	// effectively at infinity distance from the viewpoint
#ifdef YQ2_OPENFPGA
	/* world-triangle mode: z is GPU-cleared to 0 (farthest) — skip
	 * the CPU fill, it would race the queued clear */
	if (!(sw_worldtris && sw_worldtris->value &&
		OFQ2_Supports(OFQ2_CAP_PARAM_TRI) && D_GPUSpansEnabled()))
#endif
	D_DrawZSpans (s->spans, -0.9, 0, 0);
}

/*
=================
D_TurbulentSurf
=================
*/
static void
D_TurbulentSurf(surf_t *s)
{
	pface = s->msurf;
	miplevel = 0;
	cacheblock = pface->texinfo->image->pixels[0];
	cachewidth = 64;

	if (s->insubmodel)
	{
		entity_t *currententity;
		vec3_t local_modelorg;

		// FIXME: we don't want to do all this for every polygon!
		// TODO: store once at start of frame
		currententity = s->entity;
		VectorSubtract (r_origin, currententity->origin,
				local_modelorg);
		TransformVector (local_modelorg, transformed_modelorg);

		R_RotateBmodel(currententity);	// FIXME: don't mess with the frustum,
						// make entity passed in
	}

	D_CalcGradients (pface, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

	//============
	// textures that aren't warping are just flowing. Use NonTurbulentPow2 instead
	if(!(pface->texinfo->flags & SURF_WARP))
		NonTurbulentPow2 (s->spans, s->d_ziorigin, s->d_zistepu, s->d_zistepv);
	else
		TurbulentPow2 (s->spans, s->d_ziorigin, s->d_zistepu, s->d_zistepv);
	//============

#ifdef YQ2_OPENFPGA
	/* under world triangles the frame's GPU z-clear (and neighboring
	 * triangle z writes) may still be in flight; drain before the CPU
	 * z fill below (cheap when nothing is pending) */
	if (sw_worldtris && sw_worldtris->value &&
		OFQ2_Supports(OFQ2_CAP_PARAM_TRI) && D_GPUSpansEnabled())
	{
		ofq2_sync_tag = 2;
		OFQ2_PrepareForCPU();
		ofq2_sync_tag = 0;
	}
#endif

	D_DrawZSpans (s->spans, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

	if (s->insubmodel)
	{
		//
		// restore the old drawing state
		// FIXME: we don't want to do this every time!
		// TODO: speed up
		//
		VectorCopy (world_transformed_modelorg,
					transformed_modelorg);
		VectorCopy (base_vpn, vpn);
		VectorCopy (base_vup, vup);
		VectorCopy (base_vright, vright);
		R_TransformFrustum ();
	}
}

/*
==============
D_SkySurf
==============
*/
static void
D_SkySurf (surf_t *s)
{
	pface = s->msurf;
	miplevel = 0;
	if (!pface->texinfo->image)
		return;
	cacheblock = pface->texinfo->image->pixels[0];
	cachewidth = 256;

	D_CalcGradients (pface, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

#ifdef YQ2_OPENFPGA
	/* Sky textures are immutable after load — one D-cache clean per
	 * texture pointer makes the GPU's AXI fetches coherent forever. */
	if (D_GPUSpansEnabled())
	{
		OFQ2_CacheCleanOnce(cacheblock,
			(uint32_t)cachewidth * (uint32_t)((bbextentt >> 16) + 1));
	}
	{
		/* defensive scoping of the process-global permission gate */
		qboolean prev_allow_combined_z = ofq2_allow_combined_z;

		ofq2_allow_combined_z = false;
#endif

	D_DrawSpansPow2 (s->spans, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

#ifdef YQ2_OPENFPGA
		ofq2_allow_combined_z = prev_allow_combined_z;
	}
#endif

	// set up a gradient for the background surface that places it
	// effectively at infinity distance from the viewpoint
	// (the GPU span list can't co-write this constant depth, so the
	// CPU fill below always runs — fb and z are disjoint buffers, so
	// it safely overlaps any queued GPU color spans)
#ifdef YQ2_OPENFPGA
	/* with world triangles the z-buffer is GPU-cleared to 0 each
	 * frame (farthest under the unsigned compare) — the sky needs no
	 * CPU z fill, and writing it would race the queued GPU clear */
	if (!(sw_worldtris && sw_worldtris->value &&
		OFQ2_Supports(OFQ2_CAP_PARAM_TRI) && D_GPUSpansEnabled()))
#endif
	D_DrawZSpans (s->spans, -0.9, 0, 0);
}

/*
==============
D_SolidSurf

Normal surface cached, texture mapped surface
==============
*/
static void
D_SolidSurf (entity_t *currententity, surf_t *s)
{
	float mipadjust;

	if (s->insubmodel)
	{
		vec3_t local_modelorg;

		// FIXME: we don't want to do all this for every polygon!
		// TODO: store once at start of frame
		currententity = s->entity;
		VectorSubtract(r_origin, currententity->origin, local_modelorg);
		TransformVector(local_modelorg, transformed_modelorg);

		R_RotateBmodel(currententity);	// FIXME: don't mess with the frustum,
					// make entity passed in
	}

	pface = s->msurf;

	mipadjust = pface->texinfo->mipadjust;	/* hoisted to load (Mod_LoadTexinfo) */
	miplevel = D_MipLevelForScale(s->nearzi * scale_for_mip * mipadjust);

	// FIXME: make this passed in to D_CacheSurface
	pcurrentcache = D_CacheSurface (currententity, pface, miplevel);

	cacheblock = (pixel_t *)pcurrentcache->data;
	cachewidth = pcurrentcache->width;

	D_CalcGradients (pface, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

#ifdef YQ2_OPENFPGA
	/* Cache hits are already clean in SDRAM; only rebuilt blocks need
	 * a D-cache writeback before the GPU samples them. */
	if (pcurrentcache->gpu_dirty && D_GPUSpansEnabled())
	{
		OFQ2_CacheClean(cacheblock,
			(uint32_t)cachewidth * (uint32_t)((bbextentt >> 16) + 1));
		pcurrentcache->gpu_dirty = 0;
	}

	/* STAGE 1 (experimental, sw_worldtris): draw this opaque surface as
	 * z-tested GPU triangles sampling the LIT cache (same texels +
	 * z convention as D_DrawSpansGPU — lighting unchanged). The GPU
	 * walker generates the spans. Needs the per-frame GPU z-clear
	 * (RE_RenderFrame) so the z-test starts from "farthest". Bmodels
	 * keep the span path (vertex space needs the entity transform). */
	if (!s->insubmodel &&
		sw_worldtris && sw_worldtris->value &&
		OFQ2_Supports(OFQ2_CAP_PARAM_TRI) &&
		D_GPUSpansEnabled() &&
		R_DrawSurfaceLitTris(pface, miplevel,
			s->d_ziorigin, s->d_zistepu, s->d_zistepv))
	{
		static qboolean announced;

		if (!announced)
		{
			announced = true;
			Com_Printf("openfpgaOS: world lit-cache triangle path active\n");
		}
		return;	/* skip the span + z fill */
	}
#endif

	D_DrawSpansPow2 (s->spans, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

#ifdef YQ2_OPENFPGA
	/* The GPU span list co-wrote compatible depth — skip the CPU pass. */
	if (!ofq2_skip_zspans)
#endif
	D_DrawZSpans (s->spans, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

	if (s->insubmodel)
	{
		//
		// restore the old drawing state
		// FIXME: we don't want to do this every time!
		// TODO: speed up
		//
		VectorCopy (world_transformed_modelorg,
					transformed_modelorg);
		VectorCopy (base_vpn, vpn);
		VectorCopy (base_vup, vup);
		VectorCopy (base_vright, vright);
		R_TransformFrustum ();
	}
}

/*
=============
D_DrawflatSurfaces

To allow developers to see the polygon carving of the world
=============
*/
static void
D_DrawflatSurfaces (const surf_t *surface)
{
	surf_t			*s;
	int color = 0;

	for (s = &surfaces[1] ; s<surface ; s++)
	{
		if (!s->spans)
			continue;

		// make a stable color for each surface by taking the low
		// bits of the msurface pointer
		D_FlatFillSurface (s, color & 0xFF);
		D_DrawZSpans (s->spans, s->d_ziorigin, s->d_zistepu, s->d_zistepv);

		color ++;
	}
}

/*
==============
D_DrawSurfaces

Rasterize all the span lists.  Guaranteed zero overdraw.
May be called more than once a frame if the surf list overflows (higher res)
==============
*/
#ifdef YQ2_OPENFPGA
/*
==============
R_DrawWorldTris  (Stage 2)

Draw the whole visible surface stack as z-tested GPU triangles,
bypassing the Active Edge Table entirely — the GPU walker generates
the spans. Unified GPU z (cleared each frame): sky is a Z_NONE
backdrop pass, then opaque (lit cache) + water (raw, wrapped) draw
with Z_TEST_WRITE so the z-buffer resolves occlusion regardless of
order. v1 limitation: bmodels (insubmodel) are NOT drawn yet, and
water has no warp.
==============
*/
void
R_DrawWorldTris (entity_t *currententity)
{
	surf_t	*s;

	VectorSubtract (r_origin, vec3_origin, modelorg);
	TransformVector (modelorg, transformed_modelorg);
	VectorCopy (transformed_modelorg, world_transformed_modelorg);

	/* New GPU world-tri frame: drop the 0x50 object-state shadow so the first
	 * surface re-arms the sticky matrix on the hardware. */
	OFQ2_ObjectStateReset ();

	/* Mode 3 lights the opaque world via the GPU colormap; upload it (to
	 * fast + SDRAM) BEFORE the first domain flip (sky, below) so the fast
	 * colormap copy exists when the fetch routes to fast memory — else the
	 * flip would point GPU_PALOOKUP_BASE at the SDRAM copy. */
	if (sw_worldtris->value >= 3)
		R_EnsureGPUColormap ();

	/* Pass 1: sky backdrop (Z_NONE — drawn behind everything; opaque
	 * z-tests against the cleared buffer and draws over it). */
	for (s = &surfaces[2]; s < surface_p; s++)
	{
		if (!(s->flags & SURF_DRAWSKY) || s->insubmodel)
			continue;

		pface = s->msurf;
		if (!pface->texinfo->image)
			continue;
		miplevel = 0;
		cacheblock = pface->texinfo->image->pixels[0];
		cachewidth = pface->texinfo->image->width;

		ofq2_wtri_tex = pface->texinfo->image->pixels[0];
		ofq2_wtri_texw = pface->texinfo->image->width;
		ofq2_wtri_texh = pface->texinfo->image->height;
		ofq2_wtri_wrap = 1;
		ofq2_wtri_znone = 1;
		/* mode 3: fetch the raw sky from fast memory (CRAM1) so it shares
		 * the colormap world's fetch domain (no per-surface flip). */
		ofq2_wtri_ftex_addr = (sw_worldtris->value >= 3)
			? pface->texinfo->image->ftex.addr : 0u;
		if (ofq2_wtri_ftex_addr)
			OFQ2_TexBindDomain (&pface->texinfo->image->ftex);

		D_CalcGradients (pface, s->d_ziorigin, s->d_zistepu,
			s->d_zistepv);
		OFQ2_CacheCleanOnce(ofq2_wtri_tex,
			(uint32_t)ofq2_wtri_texw * (uint32_t)ofq2_wtri_texh);
		R_DrawSurfaceLitTris (pface, 0, s->d_ziorigin, s->d_zistepu,
			s->d_zistepv);
	}

	/* Pass 2: opaque (lit cache) + water (raw, wrapped) + bmodels
	 * (doors/plats, with the entity transform) — all z-tested.  Walk the
	 * surface stack FRONT-TO-BACK (high pointer = nearer, header/local.h):
	 * the GPU z-test then rejects each occluded pixel's framebuffer + z
	 * write, so near surfaces painted first save the far overdraw the old
	 * back-to-front order (a span-path leftover) always paid.  Correctness
	 * is unchanged — the z-buffer makes draw order irrelevant to the result;
	 * only coplanar z-ties flip their tie-breaker (decals/trim — watch). */
	for (s = surface_p - 1; s >= &surfaces[2]; s--)
	{
		float mipadjust;
		qboolean bmodel = s->insubmodel;
		entity_t *sent = bmodel ? s->entity : currententity;

		if (s->flags & (SURF_DRAWSKY | SURF_DRAWBACKGROUND))
			continue;

		pface = s->msurf;

		if (bmodel)
		{
			/* arm the bmodel's transform (mirrors D_SolidSurf /
			 * R_DrawBEntitiesOnList): modelorg = view in entity
			 * space, transformed_modelorg for D_CalcGradients, then
			 * R_RotateBmodel for the projection. ofq2_wtri_model
			 * points the vertex collector at the entity's model. */
			VectorCopy (s->entity->origin, r_entorigin);
			VectorSubtract (r_origin, r_entorigin, modelorg);
			TransformVector (modelorg, transformed_modelorg);
			R_RotateBmodel (s->entity);
			ofq2_wtri_model = s->entity->model;
		}

		mipadjust = pface->texinfo->mipadjust;	/* hoisted to load (Mod_LoadTexinfo) */
		miplevel = D_MipLevelForScale (s->nearzi * scale_for_mip *
			mipadjust);

		if (s->flags & SURF_DRAWTURB)
		{
			/* water: raw 64x64 texture, power-of-two wrap, no warp */
			cacheblock = pface->texinfo->image->pixels[0];
			cachewidth = 64;
			ofq2_wtri_tex = pface->texinfo->image->pixels[0];
			ofq2_wtri_texw = 64;
			ofq2_wtri_texh = 64;
			ofq2_wtri_wrap = 1;
			ofq2_wtri_znone = 0;
			ofq2_wtri_ftex_addr = (sw_worldtris->value >= 3)
				? pface->texinfo->image->ftex.addr : 0u;
			if (ofq2_wtri_ftex_addr)
				OFQ2_TexBindDomain (&pface->texinfo->image->ftex);
			D_CalcGradients (pface, s->d_ziorigin, s->d_zistepu,
				s->d_zistepv);
			OFQ2_CacheCleanOnce(ofq2_wtri_tex, 64u * 64u);
			R_DrawSurfaceLitTris (pface, miplevel, s->d_ziorigin,
				s->d_zistepu, s->d_zistepv);
		}
		else if (sw_worldtris->value >= 3)
		{
			/* opaque/bmodel, colormap mode: draw from the RAW static
			 * texture (-> CRAM1) with GPU-colormap per-vertex light, NO
			 * surface cache — this is what kills the relight/texel-rebuild
			 * (`surf`) and the CPU AET (`se`). Degenerate surfaces are
			 * skipped (no mixed-domain lit-cache fallback). Tradeoff:
			 * per-vertex Gouraud vs the cache's per-pixel lightmap. */
			D_CalcGradients (pface, s->d_ziorigin, s->d_zistepu,
				s->d_zistepv);
			R_DrawSurfaceTrisQ2 (pface, miplevel, sent,
				s->d_ziorigin, s->d_zistepu, s->d_zistepv);
		}
		else
		{
			/* opaque/bmodel (sw_worldtris==2): lit surface cache, z-test.
			 * World surfaces take the GPU transform path, which derives its
			 * own planes + clamps from the surface extents — so the
			 * D_CalcGradients solve (~15ms `se`) is pure redundant work and
			 * is skipped.  Bmodels (no xform cap match) fall to the CPU-solve
			 * path, which still needs the gradients. */
			qboolean gpu_xform = OFQ2_Supports (OFQ2_CAP_XFORM_TRI) &&
				!bmodel;
			ofq2_wtri_tex = NULL;
			ofq2_wtri_wrap = 0;
			ofq2_wtri_znone = 0;
			pcurrentcache = D_CacheSurface (sent, pface, miplevel);
			cacheblock = (pixel_t *)pcurrentcache->data;
			cachewidth = pcurrentcache->width;
			if (!gpu_xform)
				D_CalcGradients (pface, s->d_ziorigin, s->d_zistepu,
					s->d_zistepv);
			if (pcurrentcache->gpu_dirty && D_GPUSpansEnabled())
			{
				/* cache rows = D_CalcGradients' (bbextentt>>16)+1, computed
				 * directly here since we skipped it for the GPU path. */
				int32_t bbt = (((int32_t)pface->extents[1] << 16)
					>> miplevel) - 1;
				uint32_t cache_h = gpu_xform
					? (uint32_t)((bbt >> 16) + 1)
					: (uint32_t)((bbextentt >> 16) + 1);
				OFQ2_CacheClean (cacheblock,
					(uint32_t)cachewidth * cache_h);
				pcurrentcache->gpu_dirty = 0;
			}
			R_DrawSurfaceLitTris (pface, miplevel, s->d_ziorigin,
				s->d_zistepu, s->d_zistepv);
		}

		if (bmodel)
		{
			/* restore the world transform for the next surface —
			 * incl transformed_modelorg, which D_CalcGradients
			 * reads for world surfaces that follow this bmodel */
			VectorCopy (base_vpn, vpn);
			VectorCopy (base_vup, vup);
			VectorCopy (base_vright, vright);
			VectorSubtract (r_origin, vec3_origin, modelorg);
			VectorCopy (world_transformed_modelorg,
				transformed_modelorg);
			ofq2_wtri_model = NULL;
		}
	}

	ofq2_wtri_tex = NULL;
	ofq2_wtri_model = NULL;
	ofq2_wtri_ftex_addr = 0;
	/* Mode 3 left the GPU fetch domain in fast memory; route it back to
	 * SDRAM so the entity/sprite/2D passes (legacy raw-pointer tex_addr)
	 * fetch correctly. No-op in modes 0-2 / on SDRAM-only targets. */
	OFQ2_TexDomainSDRAM ();
	VectorSubtract (r_origin, vec3_origin, modelorg);
	R_TransformFrustum ();
}
#endif

static void
D_DrawSurfaces (entity_t *currententity, const surf_t *surface)
{
	VectorSubtract (r_origin, vec3_origin, modelorg);
	TransformVector (modelorg, transformed_modelorg);
	VectorCopy (transformed_modelorg, world_transformed_modelorg);

	if (!sw_drawflat->value)
	{
		surf_t *s;

		for (s = &surfaces[1] ; s<surface ; s++)
		{
			if (!s->spans)
				continue;

			r_drawnpolycount++;

			if (! (s->flags & (SURF_DRAWSKY|SURF_DRAWBACKGROUND|SURF_DRAWTURB) ) )
				D_SolidSurf (currententity, s);
			else if (s->flags & SURF_DRAWSKY)
				D_SkySurf (s);
			else if (s->flags & SURF_DRAWBACKGROUND)
				D_BackgroundSurf (s);
			else if (s->flags & SURF_DRAWTURB)
				D_TurbulentSurf (s);
		}
	}
	else
		D_DrawflatSurfaces (surface);

	VectorSubtract (r_origin, vec3_origin, modelorg);
	R_TransformFrustum ();
}
