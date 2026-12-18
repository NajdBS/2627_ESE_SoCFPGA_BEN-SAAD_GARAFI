-- hdmi_generator.vhd
-- Générateur de timings vidéo (720p60, CEA-861 VIC 4 par défaut).
--
-- Horloge pixel : 74,25 MHz. Les compteurs h/v parcourent la trame dans l'ordre
--   [ zone active | front porch | synchro | back porch ]
-- ce qui donne directement x = h et y = v dans la zone active.
--
-- Sorties :
--   o_x, o_y      coordonnées du pixel courant (valides quand o_active = '1')
--   o_active      '1' dans la zone visible
--   o_new_frame   impulsion d'un cycle au début de la zone de blanking vertical
--                 (juste après le dernier pixel visible) : le moment idéal pour
--                 mettre à jour les sprites et lever l'interruption "frame"
--   o_hs, o_vs, o_de   signaux à envoyer à l'ADV7513 (polarité des synchros : HS_POL, VS_POL)
--
-- Valeurs usuelles :
--   720p60  (VIC 4) : 1280/110/40/220 x 720/5/5/20,  74,25 MHz, synchros positives ('1')
--   480p60  (VIC 3) :  720/16/62/60   x 480/9/6/30,   27 MHz,   synchros négatives ('0')
--
-- Latence : o_x/o_y/o_active sortent des compteurs sans registre. La logique qui
-- calcule le pixel (RGB) en aval prend PIXEL_LATENCY cycles ; hs/vs/de sont
-- retardés d'autant pour rester alignés avec le pixel.

library ieee;
use ieee.std_logic_1164.all;

entity hdmi_generator is
    generic (
        -- Horizontal
        H_ACTIVE : positive := 1280;
        H_FP     : positive := 110;
        H_SYNC   : positive := 40;
        H_BP     : positive := 220;
        -- Vertical (en lignes)
        V_ACTIVE : positive := 720;
        V_FP     : positive := 5;
        V_SYNC   : positive := 5;
        V_BP     : positive := 20;
        -- Niveau des synchros pendant l'impulsion : '1' = actif haut, '0' = actif bas
        HS_POL   : std_logic := '1';
        VS_POL   : std_logic := '1';
        -- Nombre de cycles entre (x,y) et le pixel RGB correspondant
        PIXEL_LATENCY : natural := 1
    );
    port (
        clk         : in  std_logic;     -- horloge pixel (74,25 MHz en 720p)
        reset_n     : in  std_logic;

        o_x         : out natural range 0 to H_ACTIVE - 1;
        o_y         : out natural range 0 to V_ACTIVE - 1;
        o_active    : out std_logic;
        o_new_frame : out std_logic;

        o_hs        : out std_logic;
        o_vs        : out std_logic;
        o_de        : out std_logic
    );
end entity;

architecture rtl of hdmi_generator is

    constant H_TOTAL : positive := H_ACTIVE + H_FP + H_SYNC + H_BP;
    constant V_TOTAL : positive := V_ACTIVE + V_FP + V_SYNC + V_BP;

    signal h : natural range 0 to H_TOTAL - 1;
    signal v : natural range 0 to V_TOTAL - 1;

    signal active : std_logic;
    signal hs_i   : std_logic;
    signal vs_i   : std_logic;

    -- Ligne à retard pour hs/vs/de : bits (2) = hs, (1) = vs, (0) = de
    -- pipe0 = valeur sans retard ; pipe(i) = valeur retardée de i cycles
    signal pipe0 : std_logic_vector(2 downto 0);
    type pipe_t is array (1 to PIXEL_LATENCY) of std_logic_vector(2 downto 0);
    signal pipe : pipe_t;

begin

    -- Compteurs
    process (clk, reset_n)
    begin
        if reset_n = '0' then
            h <= 0;
            v <= 0;
        elsif rising_edge(clk) then
            if h = H_TOTAL - 1 then
                h <= 0;
                if v = V_TOTAL - 1 then
                    v <= 0;
                else
                    v <= v + 1;
                end if;
            else
                h <= h + 1;
            end if;
        end if;
    end process;

    active <= '1' when h < H_ACTIVE and v < V_ACTIVE else '0';

    -- Impulsions de synchro, au niveau HS_POL / VS_POL
    hs_i <= HS_POL when h >= H_ACTIVE + H_FP and h < H_ACTIVE + H_FP + H_SYNC else not HS_POL;
    vs_i <= VS_POL when v >= V_ACTIVE + V_FP and v < V_ACTIVE + V_FP + V_SYNC else not VS_POL;

    o_active    <= active;
    o_x         <= h when h < H_ACTIVE else 0;
    o_y         <= v when v < V_ACTIVE else 0;
    o_new_frame <= '1' when h = 0 and v = V_ACTIVE else '0';

    -- Retard de PIXEL_LATENCY cycles sur hs / vs / de
    pipe0 <= hs_i & vs_i & active;

    no_delay : if PIXEL_LATENCY = 0 generate
        o_hs <= pipe0(2);
        o_vs <= pipe0(1);
        o_de <= pipe0(0);
    end generate;

    with_delay : if PIXEL_LATENCY > 0 generate
        process (clk, reset_n)
        begin
            if reset_n = '0' then
                for i in 1 to PIXEL_LATENCY loop
                    pipe(i) <= (not HS_POL) & (not VS_POL) & '0';
                end loop;
            elsif rising_edge(clk) then
                pipe(1) <= pipe0;
                for i in 2 to PIXEL_LATENCY loop
                    pipe(i) <= pipe(i - 1);
                end loop;
            end if;
        end process;

        o_hs <= pipe(PIXEL_LATENCY)(2);
        o_vs <= pipe(PIXEL_LATENCY)(1);
        o_de <= pipe(PIXEL_LATENCY)(0);
    end generate;

end architecture;
