library ieee;
use ieee.std_logic_1164.all;

entity blink is
	port (
		i_clk : in std_logic;
		i_key : in std_logic_vector(1 downto 0);
		o_leds : out std_logic_vector(7 downto 0)
	);
end entity blink;

architecture rtl of blink is
	constant counter_max : integer := 10000000;
	signal rst_n : std_logic;
	signal leds : std_logic_vector(7 downto 0) := x"01";
begin
	rst_n <= i_key(0);
	o_leds <= leds;

	process(i_clk, rst_n)
		variable counter : integer range 0 to counter_max := 0;
	begin
		if rst_n = '0' then
			counter := 0;
			leds <= x"01";
		elsif rising_edge(i_clk) then
			if counter = counter_max then
				leds(7 downto 1) <= leds(6 downto 0);
				leds(0) <= leds(7);
				counter := 0;
			else
				counter := counter + 1;
			end if;
		end if;
	end process;

end architecture rtl;