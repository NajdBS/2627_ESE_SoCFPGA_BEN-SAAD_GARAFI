-- sprites_avalon.vhd
-- IP Avalon-MM gerant jusqu'a 64 sprites rectangulaires (720p60) avec :
--   * Double buffer (ombre 50 MHz -> actif 74,25 MHz au blanking vertical)
--   * Horloge Avalon 50 MHz (clk) + horloge pixel 74,25 MHz (clk_pix)
--   * Interruption niveau sur debut de blanking vertical (new_frame)
--
-- Carte memoire (adresse mot 32 bits avs_address(8 downto 0)) :
--   0x000..0x3FC : 64 sprites x 4 mots (index = avs_address(7 downto 2))
--     +0x0 : [11:0]  = X, [27:16] = Y
--     +0x4 : [11:0]  = W, [27:16] = H   (W=0 ou H=0 desactive le sprite)
--     +0x8 : [23:0]  = Couleur RGB (R=[23:16], G=[15:8], B=[7:0])
--     +0xC : reserve (lit 0)
--   0x400 : REG_BG_COLOR   ([23:0] couleur de fond RGB)
--   0x404 : REG_COMMIT     (write bit 0 = 1 -> applique au prochain vsync ; read bit 0 = pending)
--   0x408 : REG_IRQ_ENABLE (bit 0 = active la sortie irq)
--   0x40C : REG_IRQ_ACK    (read bit 0 = irq_pending ; write bit 0 = 1 -> acquitte)

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity sprites_avalon is
    port (
        -- Domaine Avalon-MM (50 MHz)
        clk           : in  std_logic;
        reset_n       : in  std_logic;
        avs_address   : in  std_logic_vector(8 downto 0);
        avs_read      : in  std_logic;
        avs_write     : in  std_logic;
        avs_writedata : in  std_logic_vector(31 downto 0);
        avs_readdata  : out std_logic_vector(31 downto 0);
        irq           : out std_logic;

        -- Conduit video (74,25 MHz)
        clk_pix       : in  std_logic;
        pix_reset_n   : in  std_logic;
        hdmi_tx_clk   : out std_logic;
        hdmi_tx_hs    : out std_logic;
        hdmi_tx_vs    : out std_logic;
        hdmi_tx_de    : out std_logic;
        hdmi_tx_d     : out std_logic_vector(23 downto 0)
    );
end entity;

architecture rtl of sprites_avalon is

    -- Timings CEA-861 720p60 (74,25 MHz, synchros positives)
    constant H_ACTIVE : natural := 1280;
    constant H_FP     : natural := 110;
    constant H_SYNC   : natural := 40;
    constant H_BP     : natural := 220;
    constant H_TOTAL  : natural := H_ACTIVE + H_FP + H_SYNC + H_BP;

    constant V_ACTIVE : natural := 720;
    constant V_FP     : natural := 5;
    constant V_SYNC   : natural := 5;
    constant V_BP     : natural := 20;
    constant V_TOTAL  : natural := V_ACTIVE + V_FP + V_SYNC + V_BP;

    constant NUM_SPRITES : natural := 64;

    type shadow_sprite_t is record
        x   : unsigned(11 downto 0);
        y   : unsigned(11 downto 0);
        w   : unsigned(11 downto 0);
        h   : unsigned(11 downto 0);
        rgb : std_logic_vector(23 downto 0);
    end record;
    type shadow_array_t is array (0 to NUM_SPRITES - 1) of shadow_sprite_t;

    type active_sprite_t is record
        x1  : unsigned(11 downto 0);
        y1  : unsigned(11 downto 0);
        x2  : unsigned(11 downto 0);
        y2  : unsigned(11 downto 0);
        en  : std_logic;
        rgb : std_logic_vector(23 downto 0);
    end record;
    type active_array_t is array (0 to NUM_SPRITES - 1) of active_sprite_t;

    -- Registres ombre (domaine clk 50 MHz)
    signal sh_s       : shadow_array_t;
    signal sh_bg      : std_logic_vector(23 downto 0) := x"101828";
    signal irq_enable : std_logic := '0';
    signal irq_pending : std_logic := '0';
    signal commit_pending : std_logic := '0';

    -- Signaux CDC (toggles + synchroniseurs 3 bascules)
    signal commit_req_tog : std_logic := '0';
    signal commit_ack_tog : std_logic := '0';
    signal frame_tog      : std_logic := '0';

    signal ack_s0, ack_s1, ack_s2 : std_logic := '0';
    signal frm_s0, frm_s1, frm_s2 : std_logic := '0';

    signal req_s0, req_s1, req_s2 : std_logic := '0';
    signal commit_armed           : std_logic := '0';

    -- Registres actifs (domaine clk_pix 74,25 MHz)
    signal act_s  : active_array_t;
    signal act_bg : std_logic_vector(23 downto 0) := x"101828";

    -- Compteurs video & pipeline 3 etages (domaine clk_pix)
    signal h_cnt : natural range 0 to H_TOTAL - 1 := 0;
    signal v_cnt : natural range 0 to V_TOTAL - 1 := 0;

    -- Etage 1
    signal hit_s1    : std_logic_vector(0 to NUM_SPRITES - 1) := (others => '0');
    signal active_s1 : std_logic := '0';
    signal hs_s1     : std_logic := '0';
    signal vs_s1     : std_logic := '0';
    signal bg_s1     : std_logic_vector(23 downto 0) := (others => '0');

    -- Etage 2 (8 groupes de 8 sprites)
    type grp_col_t is array (0 to 7) of std_logic_vector(23 downto 0);
    signal grp_hit_s2 : std_logic_vector(0 to 7) := (others => '0');
    signal grp_col_s2 : grp_col_t := (others => (others => '0'));
    signal active_s2  : std_logic := '0';
    signal hs_s2      : std_logic := '0';
    signal vs_s2      : std_logic := '0';
    signal bg_s2      : std_logic_vector(23 downto 0) := (others => '0');

begin

    irq         <= irq_pending and irq_enable;
    hdmi_tx_clk <= clk_pix;

    --------------------------------------------------------------------
    -- 1. Domaine Avalon-MM (50 MHz) : ecriture/lecture + CDC vers clk
    --------------------------------------------------------------------
    process (clk, reset_n)
        variable idx : natural range 0 to NUM_SPRITES - 1;
        variable reg : std_logic_vector(1 downto 0);
        variable frame_pulse : std_logic;
        variable ack_pulse   : std_logic;
    begin
        if reset_n = '0' then
            for i in 0 to NUM_SPRITES - 1 loop
                sh_s(i).x   <= (others => '0');
                sh_s(i).y   <= (others => '0');
                sh_s(i).w   <= (others => '0');
                sh_s(i).h   <= (others => '0');
                sh_s(i).rgb <= (others => '0');
            end loop;

            -- Scene de demo identique au reset video
            sh_s(0).x <= to_unsigned(40, 12);   sh_s(0).y <= to_unsigned(300, 12);
            sh_s(0).w <= to_unsigned(20, 12);   sh_s(0).h <= to_unsigned(120, 12);
            sh_s(0).rgb <= x"FFFFFF";

            sh_s(1).x <= to_unsigned(1220, 12); sh_s(1).y <= to_unsigned(300, 12);
            sh_s(1).w <= to_unsigned(20, 12);   sh_s(1).h <= to_unsigned(120, 12);
            sh_s(1).rgb <= x"00E5FF";

            sh_s(2).x <= to_unsigned(632, 12);  sh_s(2).y <= to_unsigned(352, 12);
            sh_s(2).w <= to_unsigned(16, 12);   sh_s(2).h <= to_unsigned(16, 12);
            sh_s(2).rgb <= x"FFE600";

            sh_s(3).x <= to_unsigned(610, 12);  sh_s(3).y <= to_unsigned(100, 12);
            sh_s(3).w <= to_unsigned(60, 12);   sh_s(3).h <= to_unsigned(24, 12);
            sh_s(3).rgb <= x"FF3B30";

            sh_bg          <= x"101828";
            irq_enable     <= '0';
            irq_pending    <= '0';
            commit_pending <= '0';
            commit_req_tog <= '0';
            ack_s0         <= '0';
            ack_s1         <= '0';
            ack_s2         <= '0';
            frm_s0         <= '0';
            frm_s1         <= '0';
            frm_s2         <= '0';
        elsif rising_edge(clk) then
            ack_s0 <= commit_ack_tog;
            ack_s1 <= ack_s0;
            ack_s2 <= ack_s1;

            frm_s0 <= frame_tog;
            frm_s1 <= frm_s0;
            frm_s2 <= frm_s1;

            ack_pulse   := ack_s1 xor ack_s2;
            frame_pulse := frm_s1 xor frm_s2;

            if ack_pulse = '1' then
                commit_pending <= '0';
            end if;

            if frame_pulse = '1' then
                irq_pending <= '1';
            end if;

            if avs_write = '1' then
                if avs_address(8) = '0' then
                    idx := to_integer(unsigned(avs_address(7 downto 2)));
                    reg := avs_address(1 downto 0);
                    case reg is
                        when "00" =>
                            sh_s(idx).x <= unsigned(avs_writedata(11 downto 0));
                            sh_s(idx).y <= unsigned(avs_writedata(27 downto 16));
                        when "01" =>
                            sh_s(idx).w <= unsigned(avs_writedata(11 downto 0));
                            sh_s(idx).h <= unsigned(avs_writedata(27 downto 16));
                        when "10" =>
                            sh_s(idx).rgb <= avs_writedata(23 downto 0);
                        when others =>
                            null;
                    end case;
                else
                    case avs_address(1 downto 0) is
                        when "00" =>
                            sh_bg <= avs_writedata(23 downto 0);
                        when "01" =>
                            if avs_writedata(0) = '1' and commit_pending = '0' then
                                commit_req_tog <= not commit_req_tog;
                                commit_pending <= '1';
                            end if;
                        when "10" =>
                            irq_enable <= avs_writedata(0);
                        when "11" =>
                            if avs_writedata(0) = '1' and frame_pulse = '0' then
                                irq_pending <= '0';
                            end if;
                        when others =>
                            null;
                    end case;
                end if;
            end if;
        end if;
    end process;

    -- Lecture combinatoire Avalon-MM (readLatency = 0)
    process (avs_read, avs_address, sh_s, sh_bg, commit_pending, irq_enable, irq_pending)
        variable idx : natural range 0 to NUM_SPRITES - 1;
    begin
        avs_readdata <= (others => '0');
        if avs_read = '1' then
            if avs_address(8) = '0' then
                idx := to_integer(unsigned(avs_address(7 downto 2)));
                case avs_address(1 downto 0) is
                    when "00" =>
                        avs_readdata <= x"0" & std_logic_vector(sh_s(idx).y) &
                                        x"0" & std_logic_vector(sh_s(idx).x);
                    when "01" =>
                        avs_readdata <= x"0" & std_logic_vector(sh_s(idx).h) &
                                        x"0" & std_logic_vector(sh_s(idx).w);
                    when "10" =>
                        avs_readdata <= x"00" & sh_s(idx).rgb;
                    when others =>
                        avs_readdata <= (others => '0');
                end case;
            else
                case avs_address(1 downto 0) is
                    when "00"   => avs_readdata <= x"00" & sh_bg;
                    when "01"   => avs_readdata(0) <= commit_pending;
                    when "10"   => avs_readdata(0) <= irq_enable;
                    when "11"   => avs_readdata(0) <= irq_pending;
                    when others => avs_readdata <= (others => '0');
                end case;
            end if;
        end if;
    end process;

    --------------------------------------------------------------------
    -- 2. Domaine pixel (74,25 MHz) : timings + commit au blanking + 3 etages
    --------------------------------------------------------------------
    process (clk_pix, pix_reset_n)
        variable x_cur     : unsigned(11 downto 0);
        variable y_cur     : unsigned(11 downto 0);
        variable active_0  : std_logic;
        variable hs_0      : std_logic;
        variable vs_0      : std_logic;
        variable new_frame : std_logic;
        variable req_pulse : std_logic;
        variable g_hit     : std_logic;
        variable g_col     : std_logic_vector(23 downto 0);
        variable f_hit     : std_logic;
        variable f_col     : std_logic_vector(23 downto 0);
    begin
        if pix_reset_n = '0' then
            h_cnt          <= 0;
            v_cnt          <= 0;
            req_s0         <= '0';
            req_s1         <= '0';
            req_s2         <= '0';
            commit_armed   <= '0';
            commit_ack_tog <= '0';
            frame_tog      <= '0';

            for i in 0 to NUM_SPRITES - 1 loop
                act_s(i).x1  <= (others => '0');
                act_s(i).y1  <= (others => '0');
                act_s(i).x2  <= (others => '0');
                act_s(i).y2  <= (others => '0');
                act_s(i).en  <= '0';
                act_s(i).rgb <= (others => '0');
            end loop;

            -- Scene de demo visible immediatement au boot avant le lancement du jeu
            act_s(0).x1 <= to_unsigned(40, 12);   act_s(0).y1 <= to_unsigned(300, 12);
            act_s(0).x2 <= to_unsigned(60, 12);   act_s(0).y2 <= to_unsigned(420, 12);
            act_s(0).en <= '1';                   act_s(0).rgb <= x"FFFFFF";

            act_s(1).x1 <= to_unsigned(1220, 12); act_s(1).y1 <= to_unsigned(300, 12);
            act_s(1).x2 <= to_unsigned(1240, 12); act_s(1).y2 <= to_unsigned(420, 12);
            act_s(1).en <= '1';                   act_s(1).rgb <= x"00E5FF";

            act_s(2).x1 <= to_unsigned(632, 12);  act_s(2).y1 <= to_unsigned(352, 12);
            act_s(2).x2 <= to_unsigned(648, 12);  act_s(2).y2 <= to_unsigned(368, 12);
            act_s(2).en <= '1';                   act_s(2).rgb <= x"FFE600";

            act_s(3).x1 <= to_unsigned(610, 12);  act_s(3).y1 <= to_unsigned(100, 12);
            act_s(3).x2 <= to_unsigned(670, 12);  act_s(3).y2 <= to_unsigned(124, 12);
            act_s(3).en <= '1';                   act_s(3).rgb <= x"FF3B30";

            act_bg <= x"101828";

            hit_s1     <= (others => '0');
            active_s1  <= '0';
            hs_s1      <= '0';
            vs_s1      <= '0';
            bg_s1      <= (others => '0');
            grp_hit_s2 <= (others => '0');
            grp_col_s2 <= (others => (others => '0'));
            active_s2  <= '0';
            hs_s2      <= '0';
            vs_s2      <= '0';
            bg_s2      <= (others => '0');
            hdmi_tx_hs <= '0';
            hdmi_tx_vs <= '0';
            hdmi_tx_de <= '0';
            hdmi_tx_d  <= (others => '0');

        elsif rising_edge(clk_pix) then
            -- Synchronisation de la demande de commit (clk -> clk_pix)
            req_s0 <= commit_req_tog;
            req_s1 <= req_s0;
            req_s2 <= req_s1;
            req_pulse := req_s1 xor req_s2;

            -- Compteurs 720p60
            if h_cnt = H_TOTAL - 1 then
                h_cnt <= 0;
                if v_cnt = V_TOTAL - 1 then
                    v_cnt <= 0;
                else
                    v_cnt <= v_cnt + 1;
                end if;
            else
                h_cnt <= h_cnt + 1;
            end if;

            if h_cnt < H_ACTIVE and v_cnt < V_ACTIVE then
                active_0 := '1';
            else
                active_0 := '0';
            end if;

            if h_cnt >= H_ACTIVE + H_FP and h_cnt < H_ACTIVE + H_FP + H_SYNC then
                hs_0 := '1';
            else
                hs_0 := '0';
            end if;

            if v_cnt >= V_ACTIVE + V_FP and v_cnt < V_ACTIVE + V_FP + V_SYNC then
                vs_0 := '1';
            else
                vs_0 := '0';
            end if;

            if h_cnt = 0 and v_cnt = V_ACTIVE then
                new_frame := '1';
            else
                new_frame := '0';
            end if;

            if new_frame = '1' then
                frame_tog <= not frame_tog;
            end if;

            -- Commit atomique au debut du blanking vertical
            if new_frame = '1' and (commit_armed = '1' or req_pulse = '1') then
                for i in 0 to NUM_SPRITES - 1 loop
                    act_s(i).x1  <= sh_s(i).x;
                    act_s(i).y1  <= sh_s(i).y;
                    act_s(i).x2  <= sh_s(i).x + sh_s(i).w;
                    act_s(i).y2  <= sh_s(i).y + sh_s(i).h;
                    act_s(i).rgb <= sh_s(i).rgb;
                    if sh_s(i).w /= 0 and sh_s(i).h /= 0 then
                        act_s(i).en <= '1';
                    else
                        act_s(i).en <= '0';
                    end if;
                end loop;
                act_bg         <= sh_bg;
                commit_armed   <= '0';
                commit_ack_tog <= not commit_ack_tog;
            elsif req_pulse = '1' then
                commit_armed <= '1';
            end if;

            -- Etage 1 : comparaison en parallele des 64 boites englobantes
            x_cur := to_unsigned(h_cnt, 12);
            y_cur := to_unsigned(v_cnt, 12);
            for i in 0 to NUM_SPRITES - 1 loop
                if active_0 = '1' and act_s(i).en = '1' and
                   x_cur >= act_s(i).x1 and x_cur < act_s(i).x2 and
                   y_cur >= act_s(i).y1 and y_cur < act_s(i).y2 then
                    hit_s1(i) <= '1';
                else
                    hit_s1(i) <= '0';
                end if;
            end loop;
            active_s1 <= active_0;
            hs_s1     <= hs_0;
            vs_s1     <= vs_0;
            bg_s1     <= act_bg;

            -- Etage 2 : reduction de priorite 8 groupes de 8 sprites
            for g in 0 to 7 loop
                g_hit := '0';
                g_col := (others => '0');
                for k in 7 downto 0 loop
                    if hit_s1(g * 8 + k) = '1' then
                        g_hit := '1';
                        g_col := act_s(g * 8 + k).rgb;
                    end if;
                end loop;
                grp_hit_s2(g) <= g_hit;
                grp_col_s2(g) <= g_col;
            end loop;
            active_s2 <= active_s1;
            hs_s2     <= hs_s1;
            vs_s2     <= vs_s1;
            bg_s2     <= bg_s1;

            -- Etage 3 : selection finale + alignement sortie HDMI
            f_hit := '0';
            f_col := bg_s2;
            for g in 7 downto 0 loop
                if grp_hit_s2(g) = '1' then
                    f_hit := '1';
                    f_col := grp_col_s2(g);
                end if;
            end loop;

            hdmi_tx_hs <= hs_s2;
            hdmi_tx_vs <= vs_s2;
            hdmi_tx_de <= active_s2;
            if active_s2 = '0' then
                hdmi_tx_d <= x"000000";
            elsif f_hit = '1' then
                hdmi_tx_d <= f_col;
            else
                hdmi_tx_d <= bg_s2;
            end if;
        end if;
    end process;

end architecture;
