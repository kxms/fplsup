"""Create native HDR and zoom pages with a dedicated MENU route to the fpSup home page."""
import sys
import shutil
import tempfile
from pathlib import Path
from build_fpl_upstream_loader import port_home_page_table, stage_home_nbu_index, port_home_descriptors
from build_manager_page import validate_resource


def build(checkout, fp, main, baseline, output):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)/'ui'
        shutil.copytree(checkout, root, copy_function=shutil.copyfile, ignore=shutil.ignore_patterns('.git','__pycache__','out'))
        port_home_page_table(root, fp, main)
        stage_home_nbu_index(root, main)
        port_home_descriptors(root, fp, main)
        (root/'out').mkdir()
        (root/'out/MAIN_c0000000.bin').write_bytes(main)
        (root/"out/seg0_c0000000.bin").write_bytes(fp)
        sys.path.insert(0, str(root/'fpSup/uishare/tab'))
        import build_fp4 as B
        import home4_page as H
        import ft6_page as F
        import manage_page as M
        import manager_logo
        if B.home_file()[0] != baseline.read_bytes():
            raise ValueError('Upstream home generator differs from the accepted page')
        img, pool = F.stock_pool()
        page, refs, first = H.build_home(img,pool)
        pages = [(B.HOME_PAGE,(page,refs))]
        transitions = tuple(B.FT.TRANSITIONS)
        variables = B.home_file_vars(first)
        names = {B.slot_var(g,k): 'PH_'+B.slot_var(g,k)[3:] for g in B.GROUPS for k in range(6)}
        names[M.FOCUS] = 'PH_Focus'
        focus_index = len(variables)
        variables.append(None)
        for g in B.GROUPS:
            for k in range(6):
                variables.append((B.VAR_TEXT if g in B.TEXT_GROUPS else B.VAR_INT,
                                  names[B.slot_var(g,k)], ' ' if g in B.TEXT_GROUPS else 255 if g=='Choice' else 0))
        for name,title,count in [('FT_HDR','HDR',2),('FT_Zoom','Hybrid Zoom (Photo)',4)]:
            pg = M.Management(img,pool)
            # Child rows only open native choice popups. Never dispatch root jumps.
            append = pg.append_action
            def child_action(out,owner,kind,key,make):
                if kind != 'keyEvent' or key not in ('Right','OK'):
                    return append(out,owner,kind,key,make)
            pg.append_action = child_action
            M.manager_header(pg,title,title_y=M.V4_TITLE_Y)
            for k in range(count):
                rows, ids = H.setting_row(pg,k)
                pg.add(rows)
                if k == 0:
                    focus = ids[M.SELECT]
            # Use a page-local request, distinct from MainY5's ReturnCheck.
            # A popup has a focus-only MENU action. Leave it untouched.
            exits = cancels = 0
            for i in reversed(range(len(pg.seq))):
                e = pg.seq[i]
                if (F.u32(e,0) != 0x10006 or F.pool_name(pg,e) != 'keyEvent'
                        or pool.text(F.u32(e,20)) != 'Menu'):
                    continue
                actions = pg.seq[i+1:i+1+F.u32(e,16)]
                if not any(F.pool_name(pg,a)=='controlAppState' for a in actions):
                    assert len(actions)==1 and F.pool_name(pg,actions[0])=='controlFocus'
                    cancels += 1
                    continue
                owner, event = F.u32(e,24), F.u32(e,28)
                reset = pg.write(owner,event,1,B.GO_VAR,0)
                req = bytearray(pg.raw[F.row_actions_raw(pg,F.ROW_ITEM,'Right')])
                for off,value in ((20,owner),(24,event),(28,2)):
                    F.put(req,off,value)
                pg.private(req,36,'PH_Home')
                pg.seq[i+1:i+1+len(actions)] = [reset,req]
                pg.removed.extend(bytes(a) for a in actions)
                pg.added.extend([reset,req])
                F.put(e,16,2)
                exits += 1
            assert exits == count+2 and cancels == count
            pg.root_focus(M.FOCUS)
            M.enter_write(pg,B.GO_VAR,0)
            # Pre-register row 0. Never depend on a queued string-to-integer
            # write, or a remembered row from the other child, on screen entry.
            initial = (B.VAR_INT,'PH_Focus',focus)
            assert focus and variables[focus_index] in (None, initial)
            variables[focus_index] = initial
            roots = [i for i,e in enumerate(pg.seq)
                     if F.u32(e,0)==0x10006 and F.pool_name(pg,e)=='screenEvent'
                     and F.u32(e,24)==1]
            (root_event,) = roots
            idx, = [j for j in range(root_event+1,root_event+1+F.u32(pg.seq[root_event],16))
                    if F.pool_name(pg,pg.seq[j])=='controlFocus']
            old = pg.seq[idx]
            assert len(old)==45 and pool.text(F.u32(old,40))==M.FOCUS
            direct = pg.focus(*(F.u32(old,k) for k in (20,24,28)),focus)
            assert len(direct)==44 and F.u32(direct,40)==focus
            pg.seq[idx]=direct
            pg.removed.append(bytes(old))
            pg.added.append(direct)
            assert focus in pg.ob()
            keys = {pool.text(F.u32(e,20)) for e in pg.seq if F.u32(e,0)==0x10006
                    and F.u32(e,24)==focus and F.pool_name(pg,e)=='keyEvent'}
            assert {'OK','Menu','Right'} <= keys,keys
            M.chrome(pg)
            M.colour_clips(pg)
            data,refs = pg.finish()
            # Keep independent slots even for a delayed choice notification.
            mapping = dict(names)
            if name=='FT_Zoom':
                for g in B.GROUPS:
                    for k in range(4):
                        mapping[B.slot_var(g,k)] = names[B.slot_var(g,k+2)]
            refs = [(o,mapping.get(t,t)) for o,t in refs]
            if any(t.startswith('FT_') and t not in ('FT_Go','FT_Key','FT_OK','FT_Version')
                   and not t.startswith('FT_LOGO') for _,t in refs):
                raise ValueError('Unexpected root binding')
            pages.append((name,(data,refs)))
            transitions += B.open_transitions(name) + ((name,B.HOME_PAGE,'PH_Home'),)
        assert len({(a,e) for a,b,e in transitions}) == len(transitions)
        for child, count in [('FT_HDR',2), ('FT_Zoom',4)]:
            assert child.startswith('FT_'), 'fpSup requires FT_ for MainY5 GUI identity'
            assert (child,B.HOME_PAGE,'PH_Home') in transitions
            assert (B.HOME_PAGE,child,child) in transitions
            refs = dict(pages)[child][1]
            assert sum(t=='PH_Home' for _,t in refs)==count+2
            assert sum(t==B.GO_VAR for _,t in refs)==count+3
        logo=B.NBR.build([B.NBR.Resource(n,n+'.xci',blob) for n,_,blob in manager_logo.images()])
        result,info=B.ft4_file(pages,transitions,B.HOME_MACHINE,variables,B.HOME_TEXTS,logo)
        validate_resource(result)
        print(info['pages'])
        output.write_bytes(result)


if __name__=='__main__':
    checkout,fp,main,base,out=map(Path,sys.argv[1:])
    build(checkout,fp.read_bytes(),main.read_bytes(),base,out)
